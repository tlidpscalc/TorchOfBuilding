// Skills: the slots, the main skill and its supports, triggered and granted skills, Empower buffs, Elixirs,
// passives and auras, Focus strikes, the other skills Spell Burst casts.
// Steps of LoadContext::run (Build.cpp), in its order; LoadContext.h holds what they share.

#include "LoadContext.h"
#include "SkillUse.h"
#include "Restoration.h"
#include "FullDps.h"

#include "tob/Constants.h"
#include "tob/SkillDps.h"
#include "tob/Upgrades.h"

#include <format>
#include <mutex>
#include <shared_mutex>

namespace tob::load {

namespace {

// `base` is the gem's own level (20 unless the build says otherwise), before "+X Skill Level" mods.
// "+N Minion Skill Level" is the level of skills that summon Minions (tlidb /cn/: 召唤召唤物的技能等级), so a Summon skill
// takes the Minion lines too. Not a Summon skill that summons nothing: Dark Gate, Machine Army and Radical Order stay at
// their own level in game with +3 Minion Skill Level (owner, 2026-11-04).
// The Activation Medium among a skill's supports (it only goes in the first slot), or "".
std::string mediumOf(const nlohmann::json& supports) {
    for (const auto& sup : supports)
        if (sup.is_object() && sup.value("name", "").starts_with("Activation Medium:")) return sup.value("name", "");
    return {};
}

// What casts a Restoration Skill (owner, 2026-12-25: a trigger casts it on its own condition, not at Low Life): its Activation
// Medium ("when HP is lower than (20-95)%", its second value; Rejuvenation's 50%) or Preparation, else you, once Life is under
// `byHand` %. Lock On and Resonance Activation act on your own casts.
RestorationTrigger restoresOn(const nlohmann::json& supports, double byHand) {
    using On = RestorationTrigger::On;
    for (const auto& sup : supports) {
        if (!sup.is_object()) continue;
        const std::string name = sup.value("name", "");
        if (name == "Preparation") return {On::Ready, 100.0, name};
        if (!name.starts_with("Activation Medium: ") || name.ends_with(": Lock On") || name.ends_with(": Resonance Activation")) continue;
        if (name.ends_with(": Rejuvenation")) return {On::Life, 50.0, name};
        if (name.ends_with(": Severe Injury")) return {On::Severe, 100.0, name};
        const bool life = name.ends_with(": Life");
        if (!life && !name.ends_with(": Energy Shield")) return {On::Ready, 100.0, name};
        const nlohmann::json& values = arr(sup, "values");
        return {life ? On::Life : On::Shield, values.size() > 1 && values.back().is_number() ? values.back().get<double>() : 50.0, name};
    }
    return {On::Life, byHand, {}};
}

// Bull's Rage: "This skill costs Life instead of Mana".
bool costsLifeInstead(const nlohmann::json& card) {
    for (const auto& block : arr(card, "description"))
        for (const auto& l : block)
            if (l.is_string() && normalizeText(l.get<std::string>()) == "this skill costs life instead of mana") return true;
    return false;
}

// Terrain of Malice: "The supported Curse Skill becomes an instant-cast skill" (owner, 2026-11-25: no cast time).
bool instantCast(const nlohmann::json& supports) {
    return std::ranges::any_of(supports, [](const nlohmann::json& s) { return s.is_object() && s.value("name", "") == "Terrain of Malice"; });
}

// A line's shape, its numbers left out ("+10% additional cold damage taken" -> "+#% additional cold damage taken").
std::string lineShape(const std::string& line) {
    const std::string text = normalizeText(line);
    const auto digit = [&](std::size_t i) { return i < text.size() && text[i] >= '0' && text[i] <= '9'; };
    std::string shape;
    for (std::size_t i = 0; i < text.size();) {
        if (!digit(i)) {
            shape += text[i++];
            continue;
        }
        while (digit(i)) ++i;
        if (i < text.size() && text[i] == '.' && digit(i + 1))
            for (++i; digit(i);) ++i;
        shape += '#';
    }
    return shape;
}

// Debuffs a card inflicts on hit (Blizzard, owner 2026-12-02: "The skill inflicts debuff on hit: +10% additional Cold
// Damage taken for 6s", always up): the level line of that shape is the enemy's, so it is read as "Enemies take ...", a
// debuff every skill's hits take (Build.cpp addLine), not the damage you take. Freezing Point's "Debuffs inflicted when
// the supported skill hits are now affected by Empower Effect" scales it by the skill's Empower Effect (its supports are
// loaded before). Returns the shapes of the level lines it read.
std::set<std::string> inflictedDebuffs(BuildState& b, const nlohmann::json& card, const nlohmann::json& lines,
                                       const std::string& name, const std::string& source) {
    std::set<std::string> read;
    if (!card.contains("description") || !card["description"].is_array() || card["description"].empty()) return read;
    static const Re kInflicts(R"(the skill inflicts debuff on hit: (.+?) for [\d.]+ ?s\.?$)");
    static const Re kTaken(R"(^([+-]?[\d.]+% additional (?:[a-z]+ )?damage) taken$)");
    const bool empower = std::ranges::any_of(b.mods.mods(), [&](const Mod& m) {
        return m.stat == "DebuffsTakeEmpowerEffect" && m.skillScope == name;
    });
    for (const auto& summary : card["description"][0]) {
        std::smatch m;
        const std::string text = summary.is_string() ? normalizeText(summary.get<std::string>()) : "";
        if (!rxSearch(text, m, kInflicts)) continue;
        const std::string shape = lineShape(m[1].str());
        for (const auto& l : lines) {
            const std::string line = l.is_string() ? normalizeText(l.get<std::string>()) : "";
            std::smatch tm;
            if (lineShape(line) != shape || !rxMatch(line, tm, kTaken)) continue;
            addLine(b, "Enemies take " + tm[1].str(), source,
                    {.scope = name, .effectStat = empower ? "EmpowerEffect" : "", .effectScope = empower ? name : ""});
            read.insert(shape);
        }
    }
    return read;
}

int skillLevel(const BuildState& b, TagMask tags, int base = kBaseSkillLevel) {
    constexpr TagMask kSummonsNothing = bit(SkillTag::Support) | bit(SkillTag::Empower) | bit(SkillTag::Aura);
    if ((tags & bit(SkillTag::Summon)) && !(tags & kSummonsNothing)) tags |= bit(SkillTag::Minion);
    EvalContext ctx{tags, 0, &b.config};
    double levels = b.mods.sum(ModType::Base, {"SkillLevel"}, ctx);
    // The Three Saints: "Cold, Lightning, and Fire Skill Levels no longer provide Skill Level bonuses".
    if (b.mods.flag("ElementalLevelsNoBonus", ctx)) {
        constexpr TagMask kElements = bit(SkillTag::Fire) | bit(SkillTag::Cold) | bit(SkillTag::Lightning);
        for (const Mod& m : b.mods.mods())
            if (m.stat == "SkillLevel" && m.type == ModType::Base && ((m.requiredTags | m.anyTags) & kElements) && b.mods.applies(m, ctx))
                levels -= b.mods.effectiveValue(m, ctx);
    }
    return base + static_cast<int>(levels);
}

// "Cooldown cannot be reduced below 0.2s" (Supreme Descent) / "Cooldown cannot be increased above 24s" (Selves of All
// Realms), anywhere on the card: the cooldown after Cooldown Recovery Speed stays within them (owner, 2026-11-03).
std::pair<double, double> cooldownLimits(const nlohmann::json& card) {
    static const Re kFloor(R"(cooldown cannot be reduced below (\d+(?:\.\d+)?) ?s)");
    static const Re kCeiling(R"(cooldown cannot be increased above (\d+(?:\.\d+)?) ?s)");
    double floor = 0.0, ceiling = 0.0;
    auto scan = [&](const nlohmann::json& lines) {
        for (const auto& l : lines) {
            if (!l.is_string()) continue;
            const std::string text = normalizeText(l.get<std::string>());
            std::smatch m;
            if (rxSearch(text, m, kFloor)) floor = std::stod(m[1].str());
            if (rxSearch(text, m, kCeiling)) ceiling = std::stod(m[1].str());
        }
    };
    for (const auto& block : arr(card, "description"))
        if (block.is_array()) scan(block);
    return {floor, ceiling};
}

double limitCooldown(double cooldown, double floor, double ceiling) {
    if (floor > 0.0) cooldown = std::max(cooldown, floor);
    if (ceiling > 0.0) cooldown = std::min(cooldown, ceiling);
    return cooldown;
}

// A card's lines the loader took a number or a rule from, as normalizeText gives them, and how many of each (Combo
// Starters 1 and 2 can deal the same).
using ReadLines = std::map<std::string, int>;

// Of a spell's damage lines past its first, the ones the calculation counts: the extra hits read below, a Combo's stages
// (SkillDps.cpp), a Channeled skill's part at max stacks (Channelling.cpp), Hound's Fangs' Massive Fang and Moon's Dawn's
// Secondary Moonblades (Projectiles.cpp), and Shackles of Malice's Explosion, which hits a Cursed enemy instead of the
// chain (owner, 2026-12-09). Not Split Firebolt's Explosion and Small Fireballs, or Shadow Shot's Explosion.
void readSpellParts(const MainSkill& s, const std::vector<std::string>& partLines, ReadLines& read) {
    const bool all = (s.tags & bit(SkillTag::Channeled)) || s.biteThreshold > 0.0 || s.projectiles.forkRollMax > 0.0 ||
                     s.is("Shackles of Malice");
    for (std::size_t i = 1; i < partLines.size(); ++i) {
        const std::string& name = s.spellParts[i].name;
        const bool extra = std::ranges::any_of(s.extraHits, [&](const auto& hit) { return normalizeText(hit.name).starts_with(name); });
        if (all || extra || name.starts_with("combo ")) ++read[partLines[i]];
    }
}

// `read`: the parser knows no modifier in these lines, so the build's lines would call them "No DPS effect" (markReadLines).
void loadMainSkillCard(BuildState& b, const nlohmann::json& card, ReadLines& read) {
    MainSkill& s = b.main;
    const auto& stats = obj(card, "stats");
    if (stats.contains("Cast Speed")) s.baseCastSpeed = std::stod(stats["Cast Speed"].get<std::string>());
    s.noAreaOfItsOwn = stats.value("Radius", "") == "none";
    if (stats.contains("Radius") && !s.noAreaOfItsOwn) s.areaRadius = std::stod(stats["Radius"].get<std::string>());
    if (stats.contains("Terra Radius")) s.terraRadius = std::stod(stats["Terra Radius"].get<std::string>());
    if (stats.contains("Fire Bomb Radius")) s.fireBombRadius = std::stod(stats["Fire Bomb Radius"].get<std::string>());
    if (stats.contains("Fan Angle")) s.fanAngle = std::stod(stats["Fan Angle"].get<std::string>());
    if (stats.contains("Steep Strike Width")) s.steepAreaWidth = std::stod(stats["Steep Strike Width"].get<std::string>());
    s.steepAreaWidens = stats.value("Skill Area Widens", "") == "Steep Strike";
    if (stats.contains("Fissure Radius")) s.fissureRadius = std::stod(stats["Fissure Radius"].get<std::string>());
    if (stats.contains("Field Radius")) s.fieldRadius = std::stod(stats["Field Radius"].get<std::string>());
    if (stats.contains("Explosion Radius")) s.explosionRadius = std::stod(stats["Explosion Radius"].get<std::string>());
    if (stats.contains("Steep Strike Radius")) s.steepAreaRadius = std::stod(stats["Steep Strike Radius"].get<std::string>());
    if (stats.contains("Main Stat")) {
        std::string ms = stats["Main Stat"].get<std::string>();
        static const Re kWord(R"([A-Za-z]+)");
        for (auto it = std::sregex_iterator(ms.begin(), ms.end(), kWord.regex()); it != std::sregex_iterator(); ++it)
            s.mainStats.push_back(it->str());
        // Main Stats are tags of the skill in game: Onslaughter's "when the Main Skill has the Strength tag, but lacks ..." (tlidb
        // lists them apart; tli-dps-calc's skill tags 6000001, 6000002 and 6000003 are on exactly the skills with each of the three).
        for (const std::string& stat : s.mainStats)
            if (const auto tag = skillTagFromString(stat)) s.tags |= bit(*tag);
    }

    // Facts read from the skill's own row up to level 20; damaging skills repeat the level-20 row above 20 and
    // scale with the per-level multiplier instead.
    const int row = std::clamp(s.level, 1, kBaseSkillLevel);
    if (card.contains("level_damage_step") && card["level_damage_step"].is_number())
        s.levelDamageStep = card["level_damage_step"].get<double>() / 100.0;
    const auto& levels = arr(card, "levels");
    if (static_cast<int>(levels.size()) >= row && levels[row - 1].contains("added_damage_effectiveness") &&
        levels[row - 1]["added_damage_effectiveness"].is_number())
        s.addedDamageEffectiveness = levels[row - 1]["added_damage_effectiveness"].get<double>() / 100.0;
    std::string text;
    for (const auto& l : levelText(card, row)) text += normalizeText(l.get<std::string>()) + "\n";
    std::smatch m;
    auto search = [&](std::smatch& at, const Re& pattern) {
        if (!rxSearch(text, at, pattern)) return false;
        auto from = static_cast<std::size_t>(at.position(0));
        while (from < text.size() && text[from] == '\n') ++from;   // a pattern may start with the line break before its line
        from = from == 0 ? 0 : text.rfind('\n', from - 1) + 1;     // npos + 1: the first line
        int& times = read[text.substr(from, text.find('\n', from) - from)];
        times = std::max(times, 1);
        return true;
    };
    // Some cards glue the tag to the type ("Deals 560-839 SpellCold Damage.": Frost Core, Fire Burst, Sparkle, ...).
    static const Re kDeals(R"(deals? (\d+(?:\.\d+)?)-(\d+(?:\.\d+)?) (?:spell ?|attack ?|hit )?(\w+) damage)");   // "Remnant explosions deal ..."
    std::vector<std::string> partLines;   // each spell part's line
    {
        std::string part;
        for (const auto& l : levelText(card, row)) {
            const std::string line = normalizeText(l.get<std::string>());
            std::smatch pm;
            if (!line.empty() && line.back() == ':') part = line.substr(0, line.size() - 1);
            else if (rxSearch(line, pm, kDeals)) {
                s.spellParts.push_back({part.empty() ? "hit" : part, std::stod(pm[1].str()), std::stod(pm[2].str())});
                partLines.push_back(line);
            }
        }
    }
    // Damage over time skills: "Deals 932 Persistent Fire Damage every second", "Deals 981 Spell Erosion Damage every
    // second", "... every second for 2s".
    static const Re kDot(R"(deals (\d+(?:\.\d+)?) (?:persistent |spell |attack )*(\w+) damage (?:every|per) second)");
    if (search(m, kDot)) {
        s.dotPerSecond = std::stod(m[1].str());
        if (auto mask = damageTypeMaskFromString(m[2].str())) {
            for (DamageType t : kAllDamageTypeList)
                if (*mask == bit(t)) s.damageType = t;
        }
    }
    // Black Hole: "Deals 249-249 Persistent Erosion Damage", its summary's "every second ... for 4s", and "Lasts 4s".
    static const Re kHole(R"(deals (\d+(?:\.\d+)?)-\d+(?:\.\d+)? persistent (\w+) damage)");
    static const Re kHoleLasts(R"((?:^|\n)lasts (\d+(?:\.\d+)?) ?s)");
    static const Re kHoleAffliction(R"(when the skill deals damage over time, it inflicts \d+ affliction on the enemy)");   // readEmpower
    if (s.is("Black Hole") && search(m, kHole)) {
        s.dotPerSecond = std::stod(m[1].str());
        s.damageType = DamageType::Erosion;
        if (search(m, kHoleLasts)) s.dotDuration = std::stod(m[1].str());
        search(m, kHoleAffliction);
    }
    static const Re kSwampMoves(R"(shadow shot moves the existing swamp terra)");
    s.swampMoves = search(m, kSwampMoves);
    if (search(m, kDeals)) {
        s.baseMin = std::stod(m[1].str());
        s.baseMax = std::stod(m[2].str());
        if (auto mask = damageTypeMaskFromString(m[3].str())) {
            for (DamageType t : kAllDamageTypeList)
                if (*mask == bit(t)) s.damageType = t;
        }
    }
    // Barrier Burst (skills_owner.json; owner's sheet, 2026-12-29). Triggered, never used.
    static const Re kBarrierShare(R"(deals spell fire damage equal to (\d+(?:\.\d+)?)% of barrier)");
    if (search(m, kBarrierShare)) {
        s.barrierShare = std::stod(m[1].str()) / 100.0;
        s.damageType = DamageType::Fire;
        s.baseMin = s.baseMax = 1.0;   // times the share of the Barrier (Hit.cpp spellHit)
        s.autoCast = true;
    }
    // Attack hit components: a "Name:" line names the component whose "Deals X% Weapon Attack Damage" follows; some
    // cards leave out "Deals" (Berserking Blade's "Sweep Slash:" / "Steep Strike:" then "421% Weapon Attack Damage").
    static const Re kWeaponPct(R"((?:^|deals )(\d+(?:\.\d+)?)% weapon attack damage)");
    // Combo stages (owner): "Deals 6 hit(s) of damage in total"; the Finisher deals one more hit per Combo Point
    // consumed, up to a cap (Crescent Slash), or one more Clone per point with its own falloff (Spectral Slash).
    static const Re kHits(R"(deals (\d+) hit(?:\(s\)|s)? of damage in total)");
    static const Re kPerPoint(R"(deals an additional hit of damage for every combo point consumed, up to (\d+))");
    // Spectral Slash (owner's test): the Finisher always makes 1 Clone, and 2 points made 2 more; each Clone hit
    // showed 30% of the Finisher's own hit. "Up to 4 Clone(s)" caps the Clones from points, not the base one.
    static const Re kPerPointClone(R"(generates 1 additional clone for every combo point consumed, up to (\d+))");
    static const Re kCloneFalloff(R"(falloff coefficient of the clones' shotgun effect is (\d+(?:\.\d+)?)%)");
    std::string component;
    for (const auto& l : levelText(card, row)) {
        const std::string line = normalizeText(l.get<std::string>());
        std::smatch pm;
        if (!line.empty() && line.back() == ':') {
            component = line.substr(0, line.size() - 1);
            continue;
        }
        if (rxSearch(line, pm, kWeaponPct))
            s.attackComponents.push_back({component.empty() ? "hit" : component, std::stod(pm[1].str())});
        else if (s.attackComponents.empty()) continue;
        else if (line.starts_with("fires ") && line.find("in its base state") != std::string::npos)
            s.projectiles.component = s.attackComponents.back().name;
        else if (rxSearch(line, pm, kHits)) s.attackComponents.back().hits = std::stod(pm[1].str());
        else if (rxSearch(line, pm, kPerPoint)) s.attackComponents.back().hitsPerPointCap = std::stoi(pm[1].str());
        else if (line.starts_with("on hit, inflicts mark")) s.attackComponents.back().inflictsMark = true;
        else if (rxSearch(line, pm, kPerPointClone)) {
            s.attackComponents.back().hitsPerPointCap = std::stoi(pm[1].str());
            s.attackComponents.back().baseExtraHits = 1;
        }
        else if (rxSearch(line, pm, kCloneFalloff)) s.attackComponents.back().extraHitFalloffPct = std::stod(pm[1].str());
        else continue;
        ++read[line];
    }
    // Hound's Fangs (its description): "When Bite Charge reaches 10 stacks or higher, casting this skill consumes 10 stacks
    // to fire a Massive Fang".
    static const Re kBite(R"(when bite charge reaches (\d+) stacks or higher, casting this skill consumes (\d+) stacks to fire a massive fang(?:.*to enemies within ([\d.]+) ?m\b)?)");
    for (const auto& block : arr(card, "description"))
        for (const auto& l : block)
            if (l.is_string()) {
                const std::string line = normalizeText(l.get<std::string>());
                if (std::smatch bm; rxSearch(line, bm, kBite)) {
                    s.biteThreshold = std::stod(bm[2].str());
                    if (bm[3].matched) s.massiveFangRadius = std::stod(bm[3].str());
                }
            }
    // Flame Slash (its description): "When it launches a Steep Strike, it generates 3 flames".
    static const Re kSteepFlames(R"(when it launches a steep strike, it generates (\d+) flames)");
    for (const auto& block : arr(card, "description"))
        for (const auto& l : block)
            if (l.is_string()) {
                const std::string line = normalizeText(l.get<std::string>());
                if (std::smatch fm; rxSearch(line, fm, kSteepFlames)) s.steepFlames = std::stod(fm[1].str());
            }
    // Double Thrusts (its description: "thrusts forward twice"): each thrust is a hit.
    for (const auto& block : arr(card, "description"))
        for (const auto& l : block)
            if (l.is_string() && normalizeText(l.get<std::string>()).find("thrusts forward twice") != std::string::npos)
                for (auto& c : s.attackComponents)
                    if (c.name == "thrust") c.hits = 2.0;
    static const Re kExtra(R"(generates 1 additional .*? for every \+(\d+) projectile quantity, up to \+(\d+))");
    if (search(m, kExtra)) {
        s.projectiles.extraPer = std::stod(m[1].str());
        s.projectiles.extraCap = std::stoi(m[2].str());
    }
    // Terra (tlidb manual, owner 2026-10-28): "Frost Terra lasts for 6s", "The maximum stacks of Terra Charge are 1",
    // "Gain 1 stack of Terra Charge per 0.5s"; eruptions "Rains down a wave of Comets every 0.8s. This interval is
    // affected by Cast Speed" with "Each wave rains down 3 Comet(s)". Haunting Abomination's interval also takes
    // additional Cast Speed ("Bonuses and additional bonuses for Cast Speed are also applied to the Interval").
    static const Re kTerraLasts(R"((?:^|\n)(?:[\w ]*? )?(?:terra|thornfield) lasts (?:for )?(\d+(?:\.\d+)?) ?s)");
    static const Re kTerraMax(R"(the maximum stacks? of terra charge (?:are|is) (\d+))");
    static const Re kTerraRestore(R"(gain 1 stack of terra charge (?:per|every) (\d+(?:\.\d+)?) ?s)");
    static const Re kEruption(
        R"((?:rains down a wave of \w+ every|erupts every|currents generation interval:) (\d+(?:\.\d+)?) ?s\.? (?:this interval is affected by cast speed|\(affected by cast speed\)))");
    static const Re kEruptionMore(
        R"(every (\d+(?:\.\d+)?) ?s\. bonuses and additional bonuses for cast speed are also applied to the interval)");
    static const Re kEruptionHits(R"(each (?:wave rains down|eruption fires) (\d+) \w+)");
    if (search(m, kTerraLasts)) s.terra.duration = std::stod(m[1].str());
    if (search(m, kTerraMax)) s.terra.chargeMax = std::stod(m[1].str());
    if (search(m, kTerraRestore)) s.terra.chargeRestore = std::stod(m[1].str());
    if (search(m, kEruption)) s.terra.eruptionInterval = std::stod(m[1].str());
    if (search(m, kEruptionMore)) {
        s.terra.eruptionInterval = std::stod(m[1].str());
        s.terra.eruptionMoreCastSpeed = true;
    }
    if (search(m, kEruptionHits)) s.terra.eruptionHits = std::stod(m[1].str());
    static const Re kWaveToHit(R"((\d+(?:\.\d+)?)% of the damage increase per barrage wave of this skill is also applied to \w+'s hit damage)");
    if (search(m, kWaveToHit)) s.terra.barrageWaveToHit = std::stod(m[1].str()) / 100.0;
    // Sentries: "Deals damage once every 1s" / "deals damage 1 time every 1s", "Base Sentry Cast Frequency is 100% of
    // average Weapon Attack Speed", "Skill's max base Sentry quantity is 1".
    if (s.tags & bit(SkillTag::Sentry)) {
        static const Re kSentryInterval(R"(deals damage (?:once|1 time) every (\d+(?:\.\d+)?) ?s)");
        static const Re kSentryWeapon(R"(base sentry cast frequency is (?:equal to )?100% of average weapon attack speed)");
        static const Re kSentryQuantity(R"(max base sentry quantity is (\d+))");
        if (search(m, kSentryInterval)) s.sentry.interval = std::stod(m[1].str());
        s.sentry.weaponSpeed = search(m, kSentryWeapon);
        static const Re kSentryLasts(R"(sentry lasts (\d+(?:\.\d+)?) ?s)");
        if (search(m, kSentryQuantity)) s.sentry.baseQuantity = std::stod(m[1].str());
        if (search(m, kSentryLasts)) s.sentry.duration = std::stod(m[1].str());
    }
    // Whirlwind Blade's level text: "It deals damage once every 0.25s", "Projectiles will be automatically recovered after
    // 5 s" (owner's clip, 2026-12-08: the blade stops on the dummy and hits until recalled). Not Sentries' interval.
    if (!(s.tags & bit(SkillTag::Sentry))) {
        static const Re kStay(R"(it deals damage once every (\d+(?:\.\d+)?) ?s)");
        static const Re kRecall(R"(projectiles will be automatically (?:recalled|recovered) after (\d+(?:\.\d+)?) ?s)");
        std::smatch r;
        if (search(m, kStay) && search(r, kRecall)) {
            s.projectiles.stayInterval = std::stod(m[1].str());
            s.projectiles.stayDuration = std::stod(r[1].str());
        }
    }
    if (static const Re kJumpsRepeat(R"(can jump at the same enemy repetitively)"); search(m, kJumpsRepeat))
        s.projectiles.jumpsRepeat = true;
    // Ghost Blade Einherjar: "Upon reaching the max Multistrike Count, this attack causes an explosion": its Explosion
    // part comes on each attack at the max count (owner, 2026-10-30: the max count is wherever the chain ends, so the
    // last attack, and with an initial count every attack that starts there).
    // (The card's summary, not its level rows.)
    if (card.contains("description") && !card["description"].empty() && card["description"][0].is_array()) {
        static const Re kChainEnd(R"(upon reaching the max multistrike count, this attack causes an? (\w+))");
        for (const auto& l : card["description"][0]) {
            const std::string summary = normalizeText(l.get<std::string>());
            if (rxSearch(summary, m, kChainEnd)) s.chainEndComponent = m[1].str();
            static const Re kThrowJumps(R"(throws a thunderbolt that can jump (\d+) times?)");
            if (rxSearch(summary, m, kThrowJumps)) s.projectiles.throwJumps = std::stod(m[1].str());
        }
    }
    // Forking Thunder (owner, 2026-10-30): "Electric spear forks up to 2 time(s)", "Forks into 2 projectile(s) by
    // default", "Bonuses to Projectile Quantity apply to the number of Secondary Projectiles for each fork, up to +6".
    {
        static const Re kForks(R"(forks up to (\d+) times?)");
        static const Re kForkInto(R"(forks into (\d+) projectiles?(?:\(s\))? by default)");
        static const Re kForkCap(R"(secondary projectiles for each fork, up to \+(\d+))");
        if (search(m, kForkInto)) {
            s.projectiles.forkProjectiles = std::stod(m[1].str());
            if (search(m, kForks)) s.projectiles.forks = std::stoi(m[1].str());
            if (search(m, kForkCap)) s.projectiles.forkQuantityCap = std::stod(m[1].str());
        }
    }
    // Moon's Dawn (owner, 2026-12-07): "Forks into 1-7 Projectile(s) on hit", the Secondary Moonblades of its second part.
    static const Re kForkRoll(R"(forks into (\d+)-(\d+) projectiles?(?:\(s\))? on hit)");
    if (search(m, kForkRoll) && s.spellParts.size() >= 2) {
        s.projectiles.forkRollMin = std::stod(m[1].str());
        s.projectiles.forkRollMax = std::stod(m[2].str());
    }
    if (stats.contains("Cooldown")) {
        static const Re kNumber(R"((\d+(?:\.\d+)?))");
        const std::string cd = stats["Cooldown"].get<std::string>();
        if (std::smatch cm; rxSearch(cd, cm, kNumber)) s.cardCooldown = std::stod(cm[1].str());
    }
    std::tie(s.cooldownFloor, s.cooldownCeiling) = cooldownLimits(card);
    // Flame Jet (owner): each eruption fires 2 Fire Bombs and both hit the dummy; ASSUMED the eruption's own hit lands
    // too. Storm Field: a Thunderstrike when the Currents hit 3 or more targets. Nether Grasp: a hit every 0.5 s that
    // Cast Speed does not shorten (owner). Voltaic Ripple: its damage rolls 50%-150% (average 100%, Lucky 116.7%).
    auto part = [&](const std::string& name) -> const MainSkill::SpellPart* {
        for (const auto& p : s.spellParts)
            if (p.name == name) return &p;
        return nullptr;
    };
    static const Re kFireBombs(R"(erupts (\d+) fire bomb(?:\(s\)|s)? every (\d+(?:\.\d+)?) ?s\. this interval is affected by cast speed)");
    if (search(m, kFireBombs)) {
        s.terra.eruptionInterval = std::stod(m[2].str());
        if (const auto* bomb = part("fire bomb"))
            s.extraHits.push_back({"Fire Bomb", bomb->min, bomb->max, std::stod(m[1].str()), 0.0});
    }
    // Blazing Meteor (owner, 2026-12-07): each projectile hit leaves an Ash and the next one detonates it, so in a fight
    // one Ash explosion lands with each hit (an Ash takes one hit; the dummy can be hit by many at full damage).
    if (const auto* ash = part("ash"))
        s.extraHits.push_back({"Ash explosion", ash->min, ash->max, 1.0, 0.0});
    if (const auto* strike = part("thunderstrike"); strike && s.spellParts.size() >= 2)
        s.extraHits.push_back({"Thunderstrike", strike->min, strike->max, 1.0, 3.0});
    static const Re kGrasp(
        R"(creates a nether grasp to hit enemies every (\d+(?:\.\d+)?) ?s, dealing (\d+(?:\.\d+)?)-(\d+(?:\.\d+)?) spell)");
    if (search(m, kGrasp)) {
        s.terra.eruptionInterval = std::stod(m[1].str());
        s.terra.eruptionFixed = true;
        s.baseMin = std::stod(m[2].str());
        s.baseMax = std::stod(m[3].str());
    }
    if (text.find("this damage changes randomly between 50% and 150%") != std::string::npos) s.dotRandomRoll = true;
    // True Flame Immolation (in-game tooltip, owner 2026-10-28): 233 per Focus or Tenacity Blessing stack consumed, and
    // "For every 1% Cooldown Recovery Speed, grants Focus Blessing and Tenacity Blessing with 2.5% Max Stacks after this
    // skill is cast", which makes the skill a source of both.
    static const Re kPerBlessing(R"(for each stack of focus blessing or tenacity blessing consumed)");
    if (search(m, kPerBlessing)) s.damagePerBlessingConsumed = true;
    static const Re kRefill(
        R"(for every (\d+(?:\.\d+)?)% cooldown recovery speed, grants focus blessing and tenacity blessing with (\d+(?:\.\d+)?)% max stacks)");
    if (search(m, kRefill)) {
        s.blessingRefillPerRecovery = std::stod(m[2].str()) / std::stod(m[1].str());
        for (const char* stat : {"FocusBlessingSource", "TenacityBlessingSource"}) {
            Mod source;
            source.stat = stat;
            source.type = ModType::Flag;
            source.value = 1.0;
            source.source = "Skill: " + s.name;
            b.mods.add(source);
        }
    }
    static const Re kFalloff(
        R"((?:shotgun effect falloff coefficient|shotgun effect falloff coefficient of this skill) is (\d+(?:\.\d+)?)%)");
    // "In general, the Projectiles shot by this skill cannot hit the same enemy" (Corrosive Throw, Split Shot, Ice Lances):
    // the card's falloff is only for what grants a Shotgun Effect (issue #8, 2026-12-03: Corrosive Throw's 5 projectiles
    // all hit the dummy).
    static const Re kNoSameEnemy(R"(projectiles (?:shot|fired) by this skill cannot hit the same enemy)");
    if (search(m, kFalloff)) {
        s.projectiles.shotgunFalloffPct = std::stod(m[1].str());
        s.projectiles.hasShotgun = !search(m, kNoSameEnemy);
    }
    // Projectile count (owner): the card's base, +1 per +1 Projectile Quantity unless the card rules it out. Skills that
    // count their own projectiles are left alone: Homing Frost Bolt (bolts per 2 Quantity), Ring of Blades (blades
    // per round), Icebound Beam (Icy Blades at max), Inexhaustible Barrage (per wave), Forking Thunder and Moon's
    // Dawn (forks).
    static const Re kBaseProjectiles(R"(fires (\d+) projectile(?:s|\(s\))? (?:in its base state|in a row))");
    if (search(m, kBaseProjectiles)) s.projectiles.base = std::stod(m[1].str());
    if (card.contains("description") && !card["description"].empty() && card["description"][0].is_array())
        for (const auto& l : card["description"][0])
            if (l.is_string() && normalizeText(l.get<std::string>()).find("that auto-aim random enemies") != std::string::npos)
                s.projectiles.autoAim = true;
    static const Re kCannotReturn(
        R"((?:projectiles|projectiles fired by this skill|projectiles of this skill) cannot (?:penetrate, jump, (?:or )?)?return|)"
        R"(projectiles launched by this skill are not affected by penetrate, jump, or return effects|)"
        R"(the projectiles fired by this skill cannot return|projectiles from this skill cannot return)");
    s.projectiles.cannotReturn = search(m, kCannotReturn);
    static const Re kCannotRecall(R"((?:projectiles|projectiles fired by this skill|projectiles of this skill) cannot [a-z, ]*\brecall\b)");
    s.projectiles.cannotRecall = search(m, kCannotRecall);
    // Hammer of Ash: "Ember Projectile: ... The skill fires 1 Projectile in its base state" (owner, 2026-12-05: the Embers
    // trace the dummy and the build's area makes them all land).
    if (s.is("Hammer of Ash")) {
        s.projectiles.component = "ember projectile";
        s.projectiles.embersOnTarget = true;
    }
    static const Re kExplosionOnDemolisher(R"(when the skill consumes demolisher charge, \w+ cause explosions? on hit)");
    // The card's summary says it (its level rows do not).
    s.explosionOnDemolisher = search(m, kExplosionOnDemolisher);
    for (const auto& group : arr(card, "description"))
        if (group.is_array())
            for (const auto& l : group)
                if (l.is_string() && rxSearch(normalizeText(l.get<std::string>()), kExplosionOnDemolisher))
                    s.explosionOnDemolisher = true;
    static const Re kBeamsHitSame(R"(the beams fired (?:and explosions caused )?by the skill can hit the same enemy)");
    static const Re kBaseBeams(R"(fires (\d+) beams? in its base state)");
    if (search(m, kBeamsHitSame)) {
        s.projectiles.beamsHitSame = true;
        if (search(m, kBaseBeams)) s.projectiles.base = std::stod(m[1].str());
    }
    static const Re kNoQuantity(
        R"(not affected by projectile quantity bonuses|projectile quantity is not affected by bonuses|)"
        R"(projectile quantity of this skill is not affected|projectile quantity does not increase)");
    // Corrosion Focus: "Orb Quantity is not affected by Projectile Quantity" (its summary).
    static const std::set<std::string> kOwnCount = {"Ring of Blades", "Icebound Beam", "Inexhaustible Barrage",
                                                    "Forking Thunder", "Moon's Dawn", "Corrosion Focus",
                                                    "Precise: Corrosion Focus"};
    // Parabolic skills (tlidb's Parabolic manual): "The Projectile Quantity of Parabolic Skills isn't affected by Quantity
    // bonuses, but every +1 Projectile Quantity increases the Skill Area of Parabolic Skills by +20%" (no DPS effect here).
    s.projectiles.quantityApplies = (s.tags & bit(SkillTag::Projectile)) && !(s.tags & bit(SkillTag::Parabolic)) &&
                                  !search(m, kNoQuantity) && !kOwnCount.contains(s.name);
    // Marked Rain of Arrows (owner, 2026-12-07): "The Explosive Arrows fired by the skill can hit the same enemy": that part
    // fires the card's projectiles ("Projectile Quantity of this skill +4" and the bonuses), all of them on the dummy at the
    // card's Shotgun falloff; "The Projectile is not affected by Projectile Quantity bonuses" is the Marked Arrow's.
    static const Re kPartHitsSame(R"(the ([a-z ]+?)s fired by the skill can hit the same enemy)");
    if (search(m, kPartHitsSame))
        for (const auto& c : s.attackComponents)
            if (c.name == m[1].str()) {
                s.projectiles.component = c.name;
                s.projectiles.componentQuantity = s.projectiles.hasShotgun = true;
            }
    static const Re kCondense(R"(base condensation time: (\d+(?:\.\d+)?)s)");
    if (search(m, kCondense)) s.projectiles.condensationTime = std::stod(m[1].str());
    static const Re kEfficiency(R"(cast speed affects .*?condensation time at (\d+(?:\.\d+)?)% efficiency)");
    if (search(m, kEfficiency)) s.projectiles.condensationCastSpeedEfficiency = std::stod(m[1].str()) / 100.0;
    readSpellParts(s, partLines, read);
}

// The main skill's card lines its loader read are used, though the parser finds no modifier in them.
void markReadLines(BuildState& b, std::size_t first, ReadLines read) {
    for (std::size_t i = first; i < b.lines.size(); ++i) {
        LineReport& l = b.lines[i];
        if (!l.ok || !l.inert) continue;
        if (const auto it = read.find(normalizeText(l.line)); it != read.end() && it->second-- > 0) l.inert = false;
    }
}

// One entry of tlidb's card text can hold several lines joined by a line break or a literal "\n" (Groundshaker: Frequent Quake,
// 29 canvas supports). A support saved by its name alone, or an older save, takes that text as it is: its lines are read one
// by one, unless the parser reads the joined text whole (Melting Strike).
nlohmann::json splitCardLines(const nlohmann::json& lines) {
    static const Re kJoin(R"(\s*(?:\\n|\n)\s*)");
    nlohmann::json out = nlohmann::json::array();
    for (const auto& l : lines) {
        const std::string text = l.is_string() ? l.get<std::string>() : "";
        if (!rxSearch(text, kJoin) || parseModLine(text).ok) {
            out.push_back(l);
            continue;
        }
        for (std::sregex_token_iterator it(text.begin(), text.end(), kJoin.regex(), -1), end; it != end; ++it)
            if (it->length() > 0) out.push_back(it->str());
    }
    return out;
}

// A canvas support's saved lines. tlidb's card text runs a Spirit Magus support's two lines together ("... against
// non-Physical Damage-50% Sealed Mana Compensation for the supported skill": Unyielding, Plague Source, the Wards), and
// older saves hold that text beside the two lines themselves: it counts as the two lines, once.
nlohmann::json canvasSavedLines(const nlohmann::json& sup) {
    static const Re kJoined(R"(^(Origin of Spirit Magus .*[A-Za-z])(-[\d.]+% Sealed Mana Compensation for the supported skill)$)");
    const nlohmann::json& saved = arr(sup, "lines");
    nlohmann::json out = nlohmann::json::array();
    for (const auto& l : saved) {
        std::smatch m;
        const std::string text = l.is_string() ? l.get<std::string>() : "";
        if (!rxMatch(text, m, kJoined)) {
            out.push_back(l);
            continue;
        }
        if (std::find(saved.begin(), saved.end(), nlohmann::json(m[2].str())) != saved.end()) continue;
        out.push_back(m[1].str());
        out.push_back(m[2].str());
    }
    return splitCardLines(out);
}

// A canvas support's fixed lines (owner's 1-star Blitz Strike tooltip, 2026-12-03): every star shows all of the card's
// lines (tlidb's first description block), but a saved support holds only the first of them and its star's tier line.
// The card's "+20% additional damage" is the 5-star bonus the star count already gives (kCanvasStarDamage); lines the
// support already holds (by shape, numbers left out) are not added twice.
void canvasFixedLines(BuildState& b, const nlohmann::json& card, const nlohmann::json& sup, const std::string& source,
                      const std::string& skill, int minions) {
    const auto& description = arr(card, "description");
    if (!description.is_array() || description.empty() || !description[0].is_array()) return;
    static const Re kRange(R"(\(#–#\))");
    auto shape = [](const std::string& line) { return rxReplace(lineShape(line), kRange, "#"); };
    std::set<std::string> held;
    // A saved line may join several of the card's lines with a line break or a literal "\n" (Freezing Point).
    static const Re kJoin(R"(\\n|\n)");
    for (const auto& l : arr(sup, "lines")) {
        if (!l.is_string()) continue;
        const std::string text = l.get<std::string>();
        for (std::sregex_token_iterator it(text.begin(), text.end(), kJoin.regex(), -1), end; it != end; ++it) held.insert(shape(*it));
    }
    // A minion skill's canvas words it "+20% additional damage for Minions summoned by the supported skill" (2026-12-07).
    static const Re kStarBonus(R"(^\+\d+% additional damage for (?:minions summoned by )?the supported skill$)", Re::NoCase);
    for (const auto& l : description[0]) {
        if (!l.is_string()) continue;
        const std::string line = l.get<std::string>();
        if (line.starts_with("Supports ") || line.starts_with("This skill can only be installed") ||
            rxMatch(line, kStarBonus) || held.contains(shape(line)))
            continue;
        addLine(b, line, source, {.scope = skill, .minions = minions});
    }
}

// A support that triggers the skill it is on, by its card.
bool triggersSupported(const nlohmann::json& support) {
    static const Re kTriggersSkill(
        R"(triggers? the supported skill|supported skill can now be triggered|triggers? a base or enhanced skill|triggers the ultimate)",
        Re::NoCase);
    const auto triggers = [&](const auto& self, const nlohmann::json& j) -> bool {
        if (j.is_string()) return rxSearch(j.get_ref<const std::string&>(), kTriggersSkill);
        return j.is_structured() && std::ranges::any_of(j, [&](const nlohmann::json& part) { return self(self, part); });
    };
    return support.contains("description") && triggers(triggers, support["description"]);
}

// Tags as a skill's supports leave them.
TagMask withSupportTags(const GameData& data, TagMask tags, const nlohmann::json& supports) {
    for (const auto& sup : supports) {
        const nlohmann::json* card = sup.is_object() ? data.skill(sup.value("name", "")) : nullptr;
        if (!card) continue;
        const TagChange change = supportTagChange(*card);
        tags = (tags | change.add) & ~change.remove;
    }
    return tags;
}

// A skill card with the Defensive tag (Frost Shield, Defensive Buffer).
bool defensiveCard(const nlohmann::json& card) {
    const nlohmann::json& tags = arr(card, "tags");
    return std::ranges::find(tags, nlohmann::json("Defensive")) != tags.end();
}

// Hammer of Ash: Upheaval: "+30% base radius for the explosions of the supported skill's Projectiles" (Areas.cpp and hammerOfAshHits);
// the parser calls the line inert.
TOB_NOINLINE double explosionRadiusMore(const nlohmann::json& card) {
    static const Re kRadius(R"(^\+?([\d.]+)% base radius for the explosions of the supported skill's projectiles$)");
    std::smatch m;
    for (const auto& group : arr(card, "description"))
        if (group.is_array())
            for (const auto& l : group)
                if (l.is_string())
                    if (const std::string text = normalizeText(l.get<std::string>()); rxMatch(text, m, kRadius)) return std::stod(m[1].str());
    return 0.0;
}

void loadSupports(BuildState& b, const GameData& data, const nlohmann::json& supports, const std::string& skill,
                  int minions = 1) {
    // A support gains the levels of every tag on its card, besides Support Skill Level and All Skills' levels: "+1
    // Fire Skill Level" raises Fire Explosion, "+1 Spell Skill Level" Overload (owner, 2026-10-29), and so does gear's
    // "Main Skill is supported by Lv. 39 Cataclysm" (owner, 2026-11-03). A support marked fixed_level keeps its level.
    auto levelOf = [&](const nlohmann::json& sup) {
        const nlohmann::json* card = data.skill(sup.value("name", ""));
        return sup.value("fixed_level", false) ? sup.value("level", kBaseSkillLevel)
                                               : skillLevel(b, bit(SkillTag::Support) | (card ? cardTags(*card) : 0),
                                                            sup.value("level", kBaseSkillLevel));
    };
    // The same support twice on one skill (a socketed gem and gear's "Main Skill is supported by"): only the copy with
    // the higher level applies (owner, 2026-11-01); the first one on a tie. A support and its Precise version are the
    // same support (owner, 2026-11-22: they cannot be on together).
    std::map<std::string, std::size_t> kept;
    for (std::size_t i = 0; i < supports.size(); ++i) {
        const auto& sup = supports[i];
        if (!sup.is_object() || sup.value("name", "").empty() || sup.contains("stars")) continue;
        auto [at, fresh] = kept.try_emplace(skillFamily(data.skills, sup.value("name", "")), i);
        if (!fresh && levelOf(sup) > levelOf(supports[at->second])) at->second = i;
    }
    for (std::size_t i = 0; i < supports.size(); ++i) {
        const auto& sup = supports[i];
        if (!sup.is_object() || sup.value("name", "").empty()) continue;   // empty support slot
        const std::string name = sup.value("name", "");
        if (auto at = kept.find(skillFamily(data.skills, name)); at != kept.end() && at->second != i) {
            const std::string other = supports[at->second].value("name", "");
            b.lines.push_back({"Support: " + name + " (" + skill + ")", "Lv. " + std::to_string(levelOf(sup)) + " " + name,
                               true, true,
                               other == name ? "inactive: a higher-level copy of this support is on the skill (only one applies)"
                                             : "inactive: " + other + " is on the skill (only one of the two applies)"});
            continue;
        }
        const nlohmann::json* card = data.skill(name);
        const int supportLevel = levelOf(sup);
        b.skillLevels[skill + "|" + name] = supportLevel;
        b.skillLevelMakeup[skill + "|" + name] = {sup.value("level", kBaseSkillLevel),
                                                 bit(SkillTag::Support) | (card ? cardTags(*card) : 0), sup.value("fixed_level", false)};
        const std::string source = "Support: " + name + " (" + skill + ")";
        // Activation Media cast the skill for the player, except Still Attack and Motionless, which attack while the
        // player stands still (owner).
        if (skill == b.main.name && name.starts_with("Activation Medium:") && name != "Activation Medium: Still Attack" &&
            name != "Activation Medium: Motionless")
            b.main.autoCast = true;
        // Triggered skills cannot activate Spell Burst, except through Burst Activation, which "attempts to trigger the
        // supported skill's Spell Burst" (owner, 2026-10-30).
        if (skill == b.main.name && card && b.main.explosionRadius > 0.0) b.main.explosionRadiusMore += explosionRadiusMore(*card);
        if (skill == b.main.name && name == "Activation Medium: Burst Activation") b.main.triggerCanBurst = true;
        if (skill == b.main.name && name.starts_with("Activation Medium:")) b.main.medium = name;
        // A main skill a support triggers counts as a Triggered Skill (owner, 2026-11-01), for "when this skill is
        // triggered" and "for Triggered Skills". Only a card that triggers the supported skill itself: "trigger
        // Multistrike" (Multistrike), double casting, marks and the like do not (owner, 2026-12-04: Multistrike turned
        // it on for Rehan2 Spectral Slash).
        if (skill == b.main.name && card && triggersSupported(*card)) b.config.flags["skill triggered"] = true;
        // Spell Tangle: "The supported skill is cast as a Spell Tangle" (owner, 2026-11-01): 2 Tangles at base, each
        // casting at your Cast Speed, + Max Tangle Quantity up to 4. Its "+25% additional damage" is read below.
        // A skill whose card says "cannot_tangle" (owner, 2026-11-08: True Flame Immolation) is never cast as a
        // Tangle; only Spell Tangle's additional damage line works on it.
        const nlohmann::json* skillCard = data.skill(skill);
        const EvalContext skillCtx{b.main.tags, 0, &b.config, skill, nullptr};
        const bool nonMainRestricted = !(b.main.tags & bit(SkillTag::Main)) && b.mods.flag("NonMainNoTangleOrBurst", skillCtx);
        const bool canTangle = !(skillCard && skillCard->value("cannot_tangle", false)) && !nonMainRestricted;
        // Activation Medium: Tangle also casts the supported skill as a Spell Tangle. Its tier lines omit that effect.
        // Only these two make a spell a Tangle (owner, 2026-12-26). Manifold Entanglement ("Creates Tangles equal to Max
        // Tangle Quantity when you use the supported skill") makes none on its own: on a Tangled skill it places them all
        // at once, and a settled fight has them all already.
        if ((name == "Spell Tangle" || name == "Activation Medium: Tangle") && skill == b.main.name && canTangle) {
            b.main.spellTangle = true;
            b.main.tags |= bit(SkillTag::Tangle);
        }
        if (name == "Clockwork Core") {
            if (skill == b.main.name && canTangle) {
                b.main.clockworkCore = true;
                b.main.tags |= bit(SkillTag::Tangle) | bit(SkillTag::ClockworkCore);
            }
            continue;
        }
        if (sup.contains("stars")) {
            int stars = std::clamp(sup.value("stars", 1), 1, 5);
            // The star bonus in the card's words: a minion skill's canvas gives it to "Minions summoned by the supported skill".
            bool forMinions = false;
            if (card && card->contains("description") && !(*card)["description"].empty() && (*card)["description"][0].is_array())
                for (const auto& l : (*card)["description"][0])
                    forMinions = forMinions || (l.is_string() && l.get<std::string>().find("additional damage for Minions summoned by the supported skill") != std::string::npos);
            if (kCanvasStarDamage[stars] > 0)
                addLine(b, "+" + std::to_string(static_cast<int>(kCanvasStarDamage[stars])) +
                               (forMinions ? "% additional damage for Minions summoned by the supported skill" : "% additional damage for the supported skill"),
                        source, {.scope = skill, .minions = minions});
            addLines(b, canvasSavedLines(sup), source, {.scope = skill, .minions = minions});
            if (card) canvasFixedLines(b, *card, sup, source, skill, minions);
            continue;
        }
        // Canvas supports (Noble, Magnificent) have tiers too, but keep their lines in the build ("stars" above).
        if (card && card->contains("tiers") && !name.ends_with("(Noble)") && !name.ends_with("(Magnificent)")) {
            for (const std::string& line : activationMediumLines(*card, sup)) addLine(b, line, source, {.scope = skill});
            continue;
        }
        // A support with fixed lines and no level table on tlidb (Thrive in Adversity): its card's lines, the second
        // block of its description.
        if (card && arr(*card, "levels").empty() && card->contains("description") &&
            (*card)["description"].is_array() && (*card)["description"].size() >= 2) {
            addLines(b, splitCardLines((*card)["description"][1]), source, {.scope = skill, .minions = minions});
            continue;
        }
        if (!card || arr(*card, "levels").empty()) {
            b.lines.push_back({source, name, false, false, "no level table for this support"});
            continue;
        }
        // Periodic Burst: "Gains a stack of buff when using the supported skill every 6s: +30% Attack and Cast Speed
        // after using a Mobility Skill" and "The buff lasts 2s": not always up (owner, 2026-11-02). ASSUMED: up for its
        // duration once per interval (2 s of every 6 s), Skill Effect Duration and Cooldown Recovery Speed not counted.
        static const Re kStackEvery(R"(gains a stack of buff when using the supported skill every ([\d.]+) ?s)",
                                            Re::NoCase);
        static const Re kBuffLasts(R"(^the buff lasts ([\d.]+) ?s$)", Re::NoCase);
        double stackUptime = 1.0;
        {
            double every = 0.0, lasts = 0.0;
            std::smatch m;
            for (const auto& l : levelText(*card, supportLevel)) {
                const std::string line = l.get<std::string>();
                if (rxSearch(line, m, kStackEvery)) every = std::stod(m[1].str());
                if (rxMatch(line, m, kBuffLasts)) lasts = std::stod(m[1].str());
            }
            if (every > 0.0 && lasts > 0.0) stackUptime = std::min(1.0, lasts / every);
        }
        const std::size_t before = b.mods.mods().size();
        for (const auto& l : levelText(*card, supportLevel)) {
            std::string line = l.get<std::string>();
            if (stackUptime < 1.0 && rxSearch(line, kStackEvery)) {
                addLine(b, line, source, {.scope = skill, .multiplier = stackUptime, .minions = minions});
                continue;
            }
            // "while the supported skill lasts" buffs everything while that skill is active.
            static const Re kLasts(R"(while the supported skill lasts)", Re::NoCase);
            if (rxSearch(line, kLasts)) {
                // A Defensive skill's: up with its defensive effect (LoadContext::readDefensive), not all the time.
                if (const nlohmann::json* supported = data.skill(skill); supported && defensiveCard(*supported)) continue;
                // Resurgence's Regain on an Empower Skill: up as long as that skill's effect (CastEffects.cpp).
                static const Re kRegain(R"(% life regain and shield regain )", Re::NoCase);
                if (rxSearch(line, kRegain)) {
                    addLine(b, line, source, {.scope = skill});
                    continue;
                }
                addLine(b, rxReplace(line, kLasts, "while " + std::string(baseSkillName(skill)) + " is active"), source);
                continue;
            }
            addLine(b, line, source, {.scope = skill, .minions = minions});
        }
        ailmentsTakeTheirOwnLine(b, before);
    }
}

// Wriggling Tango: "Every 10 s, gains the following effects in turn: The Main Skill is supported by Lv. 20 Blind and Wind
// Projectiles. Main Skill is supported by Lv. 20 Increased Area and Slow Projectile.": each pair has an equal share of the time.
// A pair's additional damage multiplies and the pairs' average is one multiplier; its other lines count at their share. A
// support that cannot support the skill, or is already on it, gives nothing. ASSUMED: they gain level bonuses, as gear's other
// supports do; nothing times a burst into the better turn.
void supportsInTurn(BuildState& b, const GameData& data, const nlohmann::json& socketed, const std::string& skill, TagMask tags) {
    std::map<std::string, std::vector<std::pair<std::string, double>>> bySource;
    for (const Mod& m : b.mods.mods())
        if (m.stat == "SupportMainSkillInTurn" && b.mods.applies(m, EvalContext{tags, 0, &b.config, skill, nullptr})) bySource[m.source].emplace_back(m.group, m.value);
    for (const auto& [source, turns] : bySource) {
        const double share = 1.0 / static_cast<double>(turns.size());
        double damage = 0.0;
        for (const auto& [pair, level] : turns) {
            const auto bar = pair.find('|');
            double factor = 1.0;
            for (const std::string& name : {pair.substr(0, bar), pair.substr(bar + 1)}) {
                const nlohmann::json* card = data.skill(name);
                if (!card) continue;
                const std::string support = card->value("name", name), family = skillFamily(data.skills, support);
                if (supportFits(data.skills, skill, support) == SupportFit::DoesNotFit ||
                    std::ranges::any_of(socketed, [&](const nlohmann::json& s) { return s.is_object() && skillFamily(data.skills, s.value("name", "")) == family; }))
                    continue;
                const int supportLevel = skillLevel(b, bit(SkillTag::Support) | cardTags(*card), static_cast<int>(level));
                for (const auto& l : levelText(*card, supportLevel)) {
                    const std::size_t before = b.mods.mods().size();
                    addLine(b, l.get<std::string>(), source + " (" + support + ")", {.scope = skill});
                    for (std::size_t i = before; i < b.mods.mods().size(); ++i) {
                        Mod& m = b.mods.mutableMods()[i];
                        const bool plain = m.stat == "Damage" && m.type == ModType::Additional && !m.per && m.conditions.empty();
                        if (plain) factor *= 1.0 + m.value / 100.0;
                        m.value *= plain ? 0.0 : share;
                    }
                }
            }
            damage += share * (factor - 1.0) * 100.0;
        }
        if (damage == 0.0) continue;
        Mod m;
        m.stat = "Damage";
        m.type = ModType::Additional;
        m.value = damage;
        m.skillScope = skill;
        m.source = source;
        b.mods.add(std::move(m));
    }
}

// Returns whether the skill is an Aura (for "when affected by 5 or more Auras").
bool loadAura(BuildState& b, const GameData& data, const std::string& name, int level, const std::string& source) {
    const nlohmann::json* card = data.skill(name);
    if (!card) {
        b.lines.push_back({source, name, false, false, "unknown aura skill"});
        return false;
    }
    const std::string auraName = card->value("name", name);
    // Precise: Cruelty's "+2.5% additional Aura Effect per stack of the buff ... (Not affected by Aura Effects)" raises only
    // Cruelty's own buff (owner, 2026-10-31), so it is scoped to the aura; so is its chance to gain stacks, which Aura
    // Effect does not scale.
    static const Re kOwnAuraEffect(R"(additional aura effect per stack of the buff|stack(?:s|\(s\))? of buffs when hitting an elite)",
                                           Re::NoCase);
    nlohmann::json shared = nlohmann::json::array();
    for (const auto& l : levelText(*card, level)) {
        if (l.is_string() && rxSearch(l.get<std::string>(), kOwnAuraEffect)) addLine(b, l.get<std::string>(), source, {.scope = auraName});
        else if (l.is_string() && l.get<std::string>().ends_with("Minion Max Life (Not affected by Aura Effects)")) addLine(b, l.get<std::string>(), source);
        else shared.push_back(l);
    }
    for (auto [it, end] = b.auraExtras.equal_range(looseKey(auraName)); it != end; ++it) shared.push_back(it->second);
    const std::size_t before = b.mods.mods().size();
    addLines(b, shared, source, {.effectStat = "AuraEffect", .effectScope = auraName});
    ailmentsTakeTheirOwnLine(b, before);
    return (cardTags(*card) & bit(SkillTag::Aura)) != 0;
}

// A Focus skill's card (tlidb Focus manual): "Activates Focus and gains a buff:" heads the buff's lines, which Focus
// Effect scales; they end at the first line about Focus Pts or a "Name:" heading. The card's other lines ("+4% additional
// damage for this skill", Thunder Focus's conversion) are the skill's own. The Focus Pts lines are read by focusStrike.
void loadFocus(BuildState& b, const nlohmann::json& card, int level, const std::string& source, bool buffOnly = false) {
    const std::string name = card.value("name", "");
    nlohmann::json buff = nlohmann::json::array(), own = nlohmann::json::array();
    bool inBuff = false;
    for (const auto& l : levelText(card, level)) {
        const std::string norm = normalizeText(l.get<std::string>());
        if (norm == "activates focus and gains a buff:") {
            inBuff = true;
            continue;
        }
        if ((!norm.empty() && norm.back() == ':') || norm.find("focus pts") != std::string::npos) inBuff = false;
        (inBuff ? buff : own).push_back(l);
    }
    addLines(b, buff, source, {.effectStat = "FocusEffect", .effectScope = name});
    if (!buffOnly) addLines(b, own, source, {.scope = name});
    b.config.flags.try_emplace("affected by focus", true);
}

// The Config flag of a summon card's own Origin ("Summon Frost Magus" -> "affected by origin of ice"), for "Origin of Ice
// gains an additional effect: ..." lines; empty for any other card.
std::string originFlag(const std::string& card) {
    for (const auto& [origin, summon] : kOriginSummons)
        if (card == summon) return std::string(kOriginFlag) + origin;
    return {};
}

// A Spirit Magus summon's Origin: the lines under "Origin of Spirit Magus:" up to the next heading (the parser scales them
// by Origin of Spirit Magus Effect when worded "Gains Origin of ..."; the others get it here).
void loadOrigin(BuildState& b, const nlohmann::json& card, int level, const std::string& source) {
    nlohmann::json origin = nlohmann::json::array();
    bool in = false;
    for (const auto& l : levelText(card, level)) {
        const std::string norm = normalizeText(l.get<std::string>());
        if (norm == "origin of spirit magus:") {
            in = true;
            continue;
        }
        if (!norm.empty() && norm.back() == ':') in = false;
        if (in) origin.push_back(l);
    }
    addLines(b, origin, source, {.effectStat = "OriginEffect", .effectScope = card.value("name", "")});
    b.config.flags.try_emplace("affected by origin of spirit magus", true);
    if (const std::string flag = originFlag(card.value("name", "")); !flag.empty()) b.config.flags.try_emplace(flag, true);
}

// How a Focus skill gains and spends its Focus Pts, from its card (owner, 2026-11-03, from the cards):
// Acuteness: 25 Pts per Melee hit at most every 0.2 s; the next Melee hit at 100 Pts strikes.
// Ice: 30 Pts every 0.4 s while hitting a Frostbitten enemy; at 100 Pts its storm spends 45 every 0.5 s on Glacial Spikes.
// Corrosion: 6.5 Pts every 0.1 s; at 100 Pts each cast of another skill spends 50 on an orb explosion, at most every 0.15 s.
// Thunder: 5 Pts per 2 m moved; at 100 Pts a non-Mobility Attack spends 100 on a Thunderstrike.
// Flame: only a defeat sets it off, so it never strikes the dummy (none returned).
std::optional<BuildState::FocusStrike> focusStrike(const nlohmann::json& card, int level) {
    std::string text;
    for (const auto& l : levelText(card, level)) text += normalizeText(l.get<std::string>()) + "\n";
    BuildState::FocusStrike f;
    f.name = card.value("name", "");
    std::smatch m;
    static const Re kMelee(R"(gains ([\d.]+) focus pts on melee hits\. interval: ([\d.]+) ?s)");
    static const Re kFrostbitten(R"(gains ([\d.]+) focus pts when dealing damage to frostbitten enemies\. interval: ([\d.]+) ?s)");
    static const Re kStorm(R"(consumes ([\d.]+) focus pts every ([\d.]+) ?s)");
    static const Re kCap(R"(for every 1% focus speed, \+1% focus pts gained, up to \+([\d.]+)%)");
    static const Re kTime(R"(every ([\d.]+) ?s, the skill gains ([\d.]+) focus pts)");
    static const Re kOrb(R"(casting other skills will consume ([\d.]+) focus pts.*?interval: ([\d.]+) ?s)");
    static const Re kMoving(R"(for every ([\d.]+) ?m moved, the skill gains ([\d.]+) focus pts)");
    static const Re kIgnite(R"(gains ([\d.]+) focus pts when inflicting ignite)");
    static const Re kTriggerCap(R"(can be triggered up to (\d+) time(?:\(s\))? every ([\d.]+) ?s)");
    if (rxSearch(text, m, kMelee)) {
        f.gain = f.trigger = "melee hit";
        f.pts = std::stod(m[1].str());
        f.per = std::stod(m[2].str());
    } else if (rxSearch(text, m, kFrostbitten)) {
        f.gain = "frostbitten hit";
        f.pts = std::stod(m[1].str());
        f.per = std::stod(m[2].str());
        if (!rxSearch(text, m, kStorm)) return std::nullopt;
        f.trigger = "storm";
        f.cost = std::stod(m[1].str());
        f.minInterval = std::stod(m[2].str());
        if (rxSearch(text, m, kCap)) f.gainCap = std::stod(m[1].str()) / 100.0;
    } else if (rxSearch(text, m, kTime)) {
        f.gain = "time";
        f.per = std::stod(m[1].str());
        f.pts = std::stod(m[2].str());
        if (!rxSearch(text, m, kOrb)) return std::nullopt;
        f.trigger = "cast";
        f.cost = std::stod(m[1].str());
        f.minInterval = std::stod(m[2].str());
    } else if (rxSearch(text, m, kMoving)) {
        f.gain = "moving";
        f.per = std::stod(m[1].str());
        f.pts = std::stod(m[2].str());
        f.trigger = "attack";
    } else if (rxSearch(text, m, kIgnite)) {
        // Flame Focus: a defeat sets it off, which the dummy never gives (Flint's "on hit" changes it, loadBuild).
        f.gain = "ignite";
        f.pts = std::stod(m[1].str());
        f.trigger = "defeat";
        if (rxSearch(text, m, kTriggerCap)) f.minInterval = std::stod(m[2].str()) / std::stod(m[1].str());
    } else {
        return std::nullopt;
    }
    return f;
}

} // namespace

// Whether you use a slotted skill yourself (SkillUse.h).
bool slotUsed(const nlohmann::json& slot) {
    const std::string medium = mediumOf(arr(slot, "supports"));
    return mediumUses(medium) || (slot.value("hand_cast", true) && !mediumTriggers(medium));
}

// Skills last: their levels depend on every "+X Skill Level" mod loaded above.
void LoadContext::skillSlots() {
    skills = obj(build, "skills");
    for (const auto& slot : arr(skills, "active"))
        b.slotNames.push_back(slot.is_object() ? slot.value("name", "") : std::string());
    // Necklace of Inverse: 5 active and 4 passive skill slots, less the ones with a skill in them.
    for (const auto& [part, slots] : {std::pair{"active", 5}, {"passive", 4}}) {
        int filled = 0;
        for (const auto& s : arr(skills, part)) filled += s.is_object() && !s.value("name", "").empty() ? 1 : 0;
        b.config.vars.try_emplace(std::string("empty ") + part + " skill slot", static_cast<double>(std::max(0, slots - filled)));
    }
    // Immolating World: "Replaces the Main Skill with Lv. 23 True Flame Immolation". That skill takes the main skill's
    // slot (slot 1 when there is none) at that level, keeping the slot's supports; level mods add to it as usual.
    for (const Mod& m : b.mods.mods()) {
        if (m.stat != "ReplaceMainSkill") continue;
        const nlohmann::json* card = data.skill(m.group);
        if (!card || !skills.contains("active") || !skills["active"].is_array() || skills["active"].empty()) break;
        auto& active = skills["active"];
        const std::string replaced = skills.value("real_main", skills.value("main", ""));
        std::size_t slot = 0;
        for (std::size_t i = 0; i < active.size(); ++i)
            if (active[i].is_object() && !replaced.empty() && active[i].value("name", "") == replaced) slot = i;
        if (!active[slot].is_object()) active[slot] = {{"supports", nlohmann::json::array()}};
        const std::string name = card->value("name", m.group);
        active[slot]["name"] = name;
        active[slot]["level"] = static_cast<int>(m.value);
        if (skills.value("main", "") == replaced) skills["main"] = name;
        if (skills.contains("real_main")) skills["real_main"] = name;
        break;
    }
    b.main.name = skills.value("main", "");
    focusInActiveSlots();
    greyedSupports();
    wrongWeaponSkills();
}

// Knowledgeable: "Focus Skills can be equipped to Active Skill slots" (owner, 2027-01-02). One there works as in a Passive slot,
// so the calculation's copy of the skills has it on that list, marked "active_slot": its support slots cost an Active Skill's
// Energy. ASSUMED: it stays a Passive skill, as a Spirit Magus there does ("+1 Passive Skill Level", owner, 2026-11-07).
// In the first slot it is the main skill too ("+2 Main Skill Level", owner, 2027-01-02), which you never cast: it deals nothing
// itself, and its strikes come from a Full DPS skill's hits (FullDps.cpp focusFeeder), as with an Elixir there.
void LoadContext::focusInActiveSlots() {
    if (!skills.is_object() || !arr(skills, "active").is_array() || arr(skills, "active").empty()) return;
    for (nlohmann::json& slot : skills["active"]) {
        if (!slot.is_object() || slot.value("passive", false)) continue;
        const std::string name = slot.value("name", "");
        const nlohmann::json* card = name.empty() ? nullptr : data.skill(name);
        if (!card || !(cardTags(*card) & bit(SkillTag::Focus))) continue;
        if (name == b.main.name) {
            b.main.tags = cardTags(*card) | bit(SkillTag::Passive) | bit(SkillTag::Main);
            b.main.neverByHand = b.main.autoCast = true;
            skills["weapon_stops_main"] = true;   // nor does a Mobility skill take over (handMobilitySkill)
        }
        nlohmann::json moved = std::move(slot);
        slot = nullptr;
        moved["active_slot"] = true;
        moved["enabled"] = b.focusInActiveSlots;
        if (!b.focusInActiveSlots)
            b.lines.push_back({"Skill: " + name, name, true, true, "inactive: a Focus Skill works in an Active slot only with Knowledgeable"});
        if (!arr(skills, "passive").is_array() || !skills.contains("passive")) skills["passive"] = nlohmann::json::array();
        skills["passive"].push_back(std::move(moved));
    }
}

namespace {

// fittingSupports, kept by skill and supports: a search loads a build thousands of times with mostly the same ones. Only for a
// GameData as load() made it (as GameData::skill's index): a test may change a copy's cards.
std::vector<bool> keptFits(const GameData& data, const std::string& skill, const nlohmann::json& supports) {
    if (!data.skillIndexOf || data.skills.get_ptr<const nlohmann::json::object_t*>() != data.skillIndexOf || data.skills.size() != data.skillIndexSize)
        return fittingSupports(data.skills, skill, supports);
    static std::shared_mutex mutex;
    static std::map<std::pair<const void*, std::string>, std::vector<bool>> kept;
    std::string key = skill;
    for (const auto& s : supports) {
        key += '|';
        if (!s.is_object()) continue;
        key += s.value("name", "");
        if (s.value("trait", false) || s.contains("granted_by")) key += '*';   // never judged
    }
    const std::pair<const void*, std::string> at{data.skillIndexOf, std::move(key)};
    {
        const std::shared_lock lock(mutex);
        if (const auto it = kept.find(at); it != kept.end()) return it->second;
    }
    std::vector<bool> fits = fittingSupports(data.skills, skill, supports);
    const std::unique_lock lock(mutex);
    if (kept.size() > 20000) kept.clear();   // a long search tries many sets
    return kept[at] = std::move(fits);
}

} // namespace

// A support its skill cannot take does nothing (greyed out in game; owner, 2027-01-01): out of the calculation's copy of the
// skills before anything reads them. Its slot stays open, so the row's Energy ("row_open") is as with it.
void LoadContext::greyedSupports() {
    for (const char* kind : {"active", "passive"}) {
        const auto list = skills.is_object() ? skills.find(kind) : skills.end();
        if (list == skills.end() || !list->is_array()) continue;
        for (nlohmann::json& slot : *list) {
            const nlohmann::json* card = slot.is_object() ? data.skill(slot.value("name", "")) : nullptr;
            if (!card || !arr(slot, "supports").is_array() || arr(slot, "supports").empty()) continue;
            nlohmann::json& supports = slot["supports"];
            const std::string skill = card->value("name", slot.value("name", ""));
            const std::vector<bool> fits = keptFits(data, skill, supports);
            if (std::ranges::find(fits, false) == fits.end()) continue;
            int open = slot.value("row_open", 0);
            for (std::size_t k = 0; k < fits.size(); ++k)
                if (supports[k].is_object() && !supports[k].value("name", "").empty()) open = std::max(open, static_cast<int>(k) + 1);
            slot["row_open"] = open;
            for (std::size_t k = 0; k < fits.size(); ++k) {
                if (fits[k]) continue;
                const std::string name = supports[k].value("name", "");
                b.lines.push_back({"Support: " + name, name, true, true, "inactive: it cannot support " + skill});
                supports[k] = nullptr;
            }
        }
    }
}

// A skill the worn weapons cannot use (greyed out in game) is never cast by hand, but what triggers it still does (owner,
// 2027-01-01, with a clip: Thunder Spike on Activation Medium: Track with a hammer): as with its slot's Hand Cast box off.
// ASSUMED: the Media that keep you attacking or casting yourself (Still Attack, Motionless, Root Attack) do not get around it.
void LoadContext::wrongWeaponSkills() {
    const auto list = skills.is_object() ? skills.find("active") : skills.end();
    if (list == skills.end() || !list->is_array()) return;
    std::optional<std::vector<std::string>> held;
    for (nlohmann::json& slot : *list) {
        const nlohmann::json* card = slot.is_object() ? data.skill(slot.value("name", "")) : nullptr;
        if (!card || !card->contains("restriction")) continue;
        if (!held) held = heldTypes(data, build);
        if (weaponFits(*card, *held).value_or(true)) continue;
        const std::string name = slot.value("name", "");
        b.lines.push_back({"Skill: " + name, name, true, true, "your weapon cannot use it: only triggers cast it"});
        if (name == b.main.name) {
            b.main.wrongWeapon = true;
            // Nor does its Mobility skill take over, as with the box off (handMobilitySkill): you did not ask for that.
            if (slot.value("hand_cast", true)) skills["weapon_stops_main"] = true;
        }
        slot["hand_cast"] = false;
        if (!slot.contains("supports") || !slot["supports"].is_array()) continue;
        nlohmann::json& supports = slot["supports"];
        for (std::size_t k = 0; k < supports.size(); ++k)
            if (supports[k].is_object() && mediumUses(supports[k].value("name", ""))) {
                slot["row_open"] = std::max(slot.value("row_open", 0), static_cast<int>(k) + 1);   // its slot still costs Energy
                supports[k] = nullptr;
            }
    }
}

// Full DPS works out other skills in the main skill's place; "Main Skill" lines stay with the build's own main skill
// (owner, 2026-11-01): its Main tag, gear supports and triggers.
void LoadContext::realMainSkill() {
    realMain = skills.value("real_main", b.main.name);
}

// Empower Skills (tlidb Empower manual): "Casts the skill and gains Euphoria:" and the lines up to the next label are
// a buff on the caster, scaled by the skill's Empower Effect. Applied at the end, once the build's Cooldown Recovery
// Speed and Skill Effect Duration are known.
auto LoadContext::readEmpower(const nlohmann::json& card, int level, const std::string& name, TagMask tags) -> EmpowerBuff {
    // Other Euphoria labels (owner, 2026-11-02): Ice Bond's "The Ice Sentry grants Euphoria to the character:",
    // Arcane Circle's "Gains Euphoria when an enemy enters the Arcane Circle for the first time:", Speed Phantom's
    // "Euphoria:". Mana Boil's "Gains Euphoria upon casting the skill:" (BMlegolas, 2026-11-21: its +Spell Damage
    // reached no other skill). Thunderlight Bond's "The Thunderlight Sentry grants Euphoria to allies:", Archery Bond's
    // "Sentry grants Euphoria to Nearby allies within 4m:", Star Stalker's "While inside the area, the character gains
    // Euphoria:" (owner, 2026-11-21).
    static const Re kGains(
        R"(^(?:casts (?:the|this) skill and (?:gains? [^:]+|lets out a warcry)|at the end of the skill channeling, .* gain euphoria|)"
        R"((?:the [^:]+|sentry) grants euphoria to (?:the character|(?:nearby )?allies[^:]*)|gains euphoria (?:when|upon) [^:]+|)"
        R"(while inside the area, the character gains euphoria|euphoria):$)",
        Re::NoCase);
    // Speed Phantom: its buff's own "lasting for 1.2s", not the Remnant's "lasts 0.65s" before it.
    static const Re kLasting(R"(lasting for (\d+(?:\.\d+)?) ?s)", Re::NoCase);
    static const Re kPerStack(R"(^\+?([\d.]+)% additional empower effect for this skill for every 1 channeled stack$)");
    static const Re kAtMax(R"(stops at max channeled stacks, \+([\d.]+) ?s duration)");
    static const Re kLabel(R"(^[^:]+:$)");
    static const Re kLasts(R"(lasts (?:for )?(\d+(?:\.\d+)?) ?s)", Re::NoCase);
    static const Re kAffliction(R"(^when the skill deals damage over time, it inflicts (\d+) affliction on the enemy\. effect cooldown: ([\d.]+) ?s$)");
    EmpowerBuff buff{name, tags, nlohmann::json::array(), 0.0, 0.0, ""};
    bool inBuff = false;
    for (const auto& l : levelText(card, level)) {
        const std::string line = l.get<std::string>();
        std::smatch m;
        if (rxSearch(line, m, kLasts) && buff.duration == 0.0) buff.duration = std::stod(m[1].str());
        const std::string lower = normalizeText(line);
        if (rxMatch(lower, m, kPerStack)) buff.effectPerStack = std::stod(m[1].str());
        else if (rxMatch(lower, m, kAffliction)) buff.afflictionPerSecond = std::stod(m[1].str()) / std::stod(m[2].str());
        else if (rxSearch(lower, m, kAtMax)) buff.durationAtMax = std::stod(m[1].str());
        else if (rxMatch(line, kGains)) {
            inBuff = true;
            buff.allies = buff.allies || lower.find("allies") != std::string::npos;
        }
        else if (rxMatch(line, kLabel)) inBuff = false;
        else if (inBuff) {
            if (rxSearch(line, m, kLasting)) buff.duration = std::stod(m[1].str());
            buff.lines.push_back(line);
        }
        // Fixate: "Casts the skill and Marks enemies within 10m" (a Mark source, owner: always up).
        else if (normalizeText(line).starts_with("casts the skill and marks enemies")) addLine(b, line, "Skill: " + name);
    }
    // Dark Gate: its "Lasts 3s" is only on the card's summary, "Casts this skill and gains Euphoria: ... Lasts 3s".
    if (buff.duration == 0.0)
        for (const auto& block : arr(card, "description"))
            for (const auto& l : block)
                if (const std::string line = l.is_string() ? l.get<std::string>() : ""; line.find("Euphoria") != std::string::npos)
                    if (std::smatch m; rxSearch(line, m, kLasts)) buff.duration = std::stod(m[1].str());
    // Nourishment of Life: "Casts the skill and creates an area that follows the caster for 6s."
    static const Re kAreaFor(R"(creates an area that follows the caster for ([\d.]+) ?s)");
    if (buff.duration == 0.0)
        for (const auto& l : levelText(card, level))
            if (const std::string line = l.is_string() ? l.get<std::string>() : ""; !line.empty())
                if (std::smatch m; rxSearch(line, m, kAreaFor)) buff.duration = std::stod(m[1].str());
    static const Re kNumber(R"((\d+(?:\.\d+)?))");
    const std::string cd = obj(card, "stats").value("Cooldown", "");
    if (std::smatch m; rxSearch(cd, m, kNumber)) buff.cooldown = std::stod(m[1].str());
    std::tie(buff.cooldownFloor, buff.cooldownCeiling) = cooldownLimits(card);
    return buff;
}

// Gear-triggered curses ("Triggers Lv. 20 Timid Curse upon dealing damage to enemies"): the curse at that level
// (owner, 2026-10-31: Skill Level mods such as +2 to All Skills' Levels do not raise gear-given skills), scaled
// by Curse Effect. Gear-triggered Empower skills ("Triggers
// Lv. 20 Aim while standing still. Interval: 1 s"): the skill's own cooldown still holds the buff back, shortened by
// Cooldown Recovery Speed and lengthened by Skill Effect Duration like a slotted one (owner, 2026-10-29), and only
// while the trigger's condition holds. Other triggered skills are not modelled yet.
// Other gear-triggered skills (owner, 2026-11-01): a Warcry's buff like a slotted Warcry's, and a Defensive skill's defensive
// effect like a slotted one's (owner, 2026-12-30); skills that only deal damage add nothing (their own damage is not counted). A
// trigger's cooldown or interval holds the buff back no sooner than that. ASSUMED: a "+80% chance ... on hit" fires as soon as it can.
// "when Minions deal damage" triggers (a curse from gear): the build has Minions while it has a Summon skill.
// "The nearest Synthetic Troop Minion" lines need a Synthetic Troop skill (its card's "Synthetic Troop" tag).
void LoadContext::gearCurses() {
    // "8% of damage taken is transferred to a random Minion": a Summon Skill in any slot, a Magus in a passive one too.
    for (const char* slots : {"active", "passive"})
        for (const auto& s : arr(skills, slots))
            if (const nlohmann::json* card = s.is_object() && s.value("enabled", true) ? data.skill(s.value("name", "")) : nullptr;
                card && (cardTags(*card) & bit(SkillTag::Summon))) {
                b.config.flags.try_emplace("summons minions", true);
                if (cardTags(*card) & bit(SkillTag::SpiritMagus)) b.config.flags.try_emplace("spirit magus nearby", true);
            }
    for (const auto& s : arr(skills, "active"))
        if (const nlohmann::json* card = s.is_object() ? data.skill(s.value("name", "")) : nullptr;
            card && (cardTags(*card) & bit(SkillTag::Summon))) {
            b.config.flags.try_emplace("has minions", true);
            for (const auto& tag : arr(*card, "tags"))
                if (tag.is_string() && tag.get<std::string>() == "Synthetic Troop")
                    b.config.flags.try_emplace("has synthetic troops", true);
        }
}

// Allies an aura affects ("+5% Aura Effect for each ally affected", Precise: Safety in Numbers): your minions and
// your follower (owner, 2026-11-02). A Summon skill's "summons up to N Minions" or "Summons N ...", else 1.
// Config "allies affected" sets it.
void LoadContext::auraAllies() {
    {
        double allies = build.contains("follower") && !build["follower"].value("name", "").empty() ? 1.0 : 0.0;
        static const Re kSummons(R"(summons (?:up to )?(\d+) )", Re::NoCase);
        for (const auto& s : arr(skills, "active")) {
            const nlohmann::json* card = s.is_object() ? data.skill(s.value("name", "")) : nullptr;
            if (!card || !(cardTags(*card) & bit(SkillTag::Summon))) continue;
            int count = 1;
            for (const auto& block : arr(*card, "description"))
                for (const auto& l : block.is_array() ? block : nlohmann::json::array({block})) {
                    std::smatch sm;
                    const std::string text = l.is_string() ? l.get<std::string>() : "";
                    if (rxSearch(text, sm, kSummons)) count = std::max(count, std::stoi(sm[1].str()));
                }
            allies += troops(*card, count);
        }
        b.config.vars.try_emplace("allies affected", allies);
    }
    // "Triggers ... while standing still": the player stops now and then to trigger it (owner, 2026-11-02).
    b.config.flags.try_emplace("stands still to trigger gear skills", true);
    // Flags the gear triggers and Blur sources read (owner, 2026-11-03): a Terra skill in the build ("chance to gain Blur
    // when casting a Terra Skill"), a way to gain Tenacity Blessing ("Gaining Tenacity Blessing triggers Lv. 25 Scorch"),
    // being Ignited yourself (Dragon Breath Armor), and moving: "moved recently" is on when a line reads it, as below.
    for (const auto& s : arr(skills, "active"))
        if (const nlohmann::json* card = s.is_object() ? data.skill(s.value("name", "")) : nullptr;
            card && (cardTags(*card) & bit(SkillTag::Terra)))
            b.config.flags.try_emplace("has terra skill", true);
    for (const Mod& m : b.mods.mods()) {
        if (m.stat.starts_with("TenacityBlessingSource") && !m.stat.ends_with("OffDummy"))
            b.config.flags.try_emplace("gains tenacity blessing", true);
        if (m.stat == "SelfIgnited") b.config.flags.try_emplace("you are ignited", true);
        // Gemma's Purgatory follows you: the dummy is in it while it is up (SkillDps blends its uptime).
        if (m.stat == "PurgatorySource") b.config.flags.try_emplace("in purgatory", true);
        // Selena's Tides (owner, 2026-11-10): you and the dummy are on one unless the Config says not.
        if (m.stat == "TideSource") {
            b.config.flags.try_emplace("on the tide", true);
            b.config.flags.try_emplace("enemy on the tide", true);
        }
        // Youga's Stasis Vault (Spacetime Dictator puts it in a slot): up unless the Config says not, so the Stasis Vault
        // branch's traits change DPS when picked (owner, 2026-12-10: taken as always up).
        if (m.stat == "SpacetimeDictator") b.config.flags.try_emplace("stasis vault active", true);
        // Rosa's Holy Domain (owner, 2026-11-10): up with you and the dummy inside, Murderous Intent at its max 100,
        // unless the Config says not (HolyDomain.cpp; set here so Defences sees them too). Desperation's No Guard
        // counts the channeled stacks lost: its max 2 plus Max Channeled Stacks lines.
        if (m.stat == "HolyDomainSource") {
            b.config.flags.try_emplace("inside the holy domain", true);
            b.config.vars.try_emplace("murderous intent", 100.0);
            b.config.vars.try_emplace("holy domain up", 1.0);
            b.config.vars.try_emplace("improvision stacks", 0.0);   // Improvision: no Block on a dummy unless set
        }
        if (m.stat == "DesperationStacks") {
            const EvalContext ctx{0, 0, &b.config, "", nullptr};
            b.config.vars.try_emplace("no guard stacks lost",
                                      m.value + std::max(0.0, b.mods.sum(ModType::Base, {"MaxChanneledStacks"}, ctx)));
        }
        if (m.stat == "TriggeredSkill" &&
            std::ranges::any_of(m.conditions, [](const Condition& c) { return c.flag == "moved recently"; }))
            b.config.flags.try_emplace("moved recently", true);
    }
}

// Dual Kismet: Twin Cities: "Every 4s, alternate between gaining Lv. 12 Delayed Pain and Frost Shield for 5s" (owner, 2026-12-26:
// it counts), so each is up 5 s of every 8. With the skill from another place too the strongest copy counts alone (strongestBuffs).
// ASSUMED: your Skill Effect Duration and Cooldown Recovery Speed change neither time.
void LoadContext::gainedDefensive() {
    for (const Mod& m : std::vector<Mod>(b.mods.mods())) {
        if (m.stat != "GainsDefensive") continue;
        const auto first = m.group.find('|'), last = m.group.rfind('|');
        const nlohmann::json* card = data.skill(m.group.substr(0, first));
        if (!card) continue;
        const std::string name = card->value("name", "");
        EmpowerBuff buff = readDefensive(*card, static_cast<int>(m.value), name, cardTags(*card), nlohmann::json::array());
        buff.duration = std::stod(m.group.substr(first + 1));
        buff.cooldown = 0.0;
        buff.minInterval = std::stod(m.group.substr(last + 1));
        buff.fixedTimes = true;
        buff.triggered = true;
        if (!buff.lines.empty()) empowerBuffs.push_back(std::move(buff));
    }
}

// The Config's switched-off flags are applied at the end of a load, so they are checked here too.
bool LoadContext::switchedOff(const std::string& condition) const {
    return !condition.empty() && (!b.config.flag(condition) ||
                                  std::ranges::any_of(arr(cfg, "flags_off"), [&](const nlohmann::json& f) { return f == condition; }));
}

void LoadContext::triggeredSkills() {
    gainedDefensive();
    std::vector<std::tuple<std::string, int, std::string>> triggered;
    std::map<std::string, double> triggerInterval;
    std::vector<std::pair<std::string, std::pair<const nlohmann::json*, int>>> curseTriggers;   // in the order first met
    std::set<std::string> followers;   // the curses your follower inflicts
    std::map<std::string, double> curseCooldown;   // each triggered curse's line cooldown (s)
    for (const Mod& m : b.mods.mods()) {
        if (m.stat == "TriggeredSkill")
            triggered.emplace_back(m.group, static_cast<int>(m.value), m.conditions.empty() ? "" : m.conditions.front().flag);
        if (m.stat == "FollowerCurse") followers.insert(normalizeText(m.group));
        if (m.stat == "TriggeredSkillInterval") triggerInterval[m.group] = std::max(triggerInterval[m.group], m.value);
    }
    for (const auto& [skill, level, condition] : triggered) {
        const nlohmann::json* card = data.skill(skill);
        const std::string name = card ? card->value("name", skill) : skill;
        const TagMask tags = card ? cardTags(*card) : 0;
        const double interval = triggerInterval.contains(skill) ? triggerInterval[skill] : 0.0;
        if (card && (tags & (bit(SkillTag::Empower) | bit(SkillTag::Warcry)))) {
            EmpowerBuff buff = readEmpower(*card, level, name, tags);
            buff.triggered = true;
            buff.condition = condition;
            buff.minInterval = interval;
            if (tags & bit(SkillTag::Warcry)) {
                buff.warcry = true;
                static const Re kEach(R"(\b((?:for each|per) enemy affected)\b)", Re::NoCase);
                for (auto& l : buff.lines) l = rxReplace(l.get<std::string>(), kEach, "$1 by warcry");
            }
            if (!buff.lines.empty()) empowerBuffs.push_back(std::move(buff));
            continue;
        }
        if (card && defensiveCard(*card)) {
            EmpowerBuff buff = readDefensive(*card, level, name, tags, nlohmann::json::array());
            buff.triggered = true;
            buff.condition = condition;
            buff.minInterval = interval;
            if (!buff.lines.empty()) empowerBuffs.push_back(std::move(buff));
            continue;
        }
        if (card && !(tags & bit(SkillTag::Curse))) {
            b.lines.push_back({"Triggered: " + name, "Triggers " + name, true, true, ""});   // its own damage is not counted
            continue;
        }
        if (!card) {
            b.lines.push_back({"Triggered: " + name, "Triggers " + name, false, false, "no skill card for " + name});
            continue;
        }
        // Only while its condition holds (Onslaughter's Dirge: "while you are wielding a Two-Handed weapon").
        if (switchedOff(condition)) {
            b.lines.push_back({"Triggered curse: " + name, "Curses enemies with " + name, true, true, "inactive: needs " + condition});
            continue;
        }
        // One curse on the enemy however many lines trigger it (a Vorax Neck's Timid on your damage and on your Minions'
        // damage, 2026-11-11): the highest level among the lines whose condition holds.
        const auto known = std::ranges::find(curseTriggers, name, &std::pair<std::string, std::pair<const nlohmann::json*, int>>::first);
        if (known == curseTriggers.end()) curseTriggers.push_back({name, {card, level}});
        else known->second.second = std::max(known->second.second, level);
        if (condition == "has minions" && std::ranges::find(b.minionCurses, name) == b.minionCurses.end()) b.minionCurses.push_back(name);
        if (followers.contains(normalizeText(skill)) && std::ranges::find(b.followerCurses, name) == b.followerCurses.end()) b.followerCurses.push_back(name);
        // The shortest cooldown among its lines renews it most often (a line with none: as often as hits come).
        if (!curseCooldown.contains(name) || interval < curseCooldown[name]) curseCooldown[name] = interval;
    }
    for (const auto& [name, cardLevel] : curseTriggers) {
        addLines(b, levelText(*cardLevel.first, cardLevel.second), "Triggered curse: " + name,
                 {.scope = name, .effectStat = "CurseEffect", .effectScope = name});
        b.config.flags["cursed"] = true;
        triggeredCurseTiming(name, *cardLevel.first, cardLevel.second, curseCooldown[name]);
        copies.push_back({.kind = "curse", .family = name, .name = name, .source = "Triggered curse: " + name, .effectStat = "CurseEffect"});
        if (std::ranges::find(b.curses, name) == b.curses.end()) b.curses.push_back(name);
    }
    // "When an Attack Skill is equipped in the second slot": the active skill slots in order (owner, 2026-11-01).
    {
        static const char* kOrdinals[] = {"first", "second", "third", "fourth", "fifth"};
        const nlohmann::json& active = arr(skills, "active");
        for (std::size_t i = 0; i < active.size() && i < std::size(kOrdinals); ++i) {
            if (!active[i].is_object()) continue;
            const nlohmann::json* card = data.skill(active[i].value("name", ""));
            const TagMask tags = card ? cardTags(*card) : 0;
            for (const auto& [tag, kind] : {std::pair{SkillTag::Attack, "attack"}, std::pair{SkillTag::Spell, "spell"},
                                            std::pair{SkillTag::Empower, "empower"}})
                if (tags & bit(tag)) b.config.flags[std::string(kind) + " skill in " + kOrdinals[i] + " slot"] = true;
        }
    }
}

// A curse a gear or talent line triggers: its card's duration, renewed on that line's cooldown or as hits come (owner,
// 2026-11-22; SkillDps.cpp curseUptime).
void LoadContext::triggeredCurseTiming(const std::string& name, const nlohmann::json& card, int level, double cooldown) {
    static const Re kLasts(R"(lasts ([\d.]+) ?s)", Re::NoCase);
    BuildState::CurseTiming timing{name, cardTags(card)};
    std::smatch m;
    for (const auto& l : levelText(card, level)) {
        const std::string line = l.get<std::string>();
        if (rxSearch(line, m, kLasts)) timing.duration = std::stod(m[1].str());
    }
    timing.by = BuildState::CurseTiming::By::Trigger;
    timing.triggerCooldown = cooldown;
    b.curseTimings.push_back(std::move(timing));
}

// Wilt Spike's level text leaves out the line its description has, as the other spikes' level text does: "100% of the
// increase or decrease on Skill Area is also applied to the Tracking Area of this skill's Shadows, up to 100%".
static void shadowTrackingShare(BuildState& b, const nlohmann::json& card, const std::string& name, int level) {
    auto isShare = [](const nlohmann::json& l) {
        return l.is_string() && l.get<std::string>().find("applied to the Tracking Area of this skill's Shadows") != std::string::npos;
    };
    if (std::ranges::any_of(levelText(card, std::clamp(level, 1, kBaseSkillLevel)), isShare)) return;
    for (const auto& block : arr(card, "description"))
        for (const auto& l : block)
            if (isShare(l)) {
                addLine(b, l.get<std::string>(), "Skill: " + name, {.scope = name});
                return;
            }
}

// Berserking Blade's buff: "This skill 2.5% Skill Area for each stack of buff", "Stacks up to 20 time(s)." in the card's "Buff:"
// block. Its limit is a line of its own there, so it is read from the block: held at max while the skill keeps hitting, as
// Wilt Spike's (owner), a stack a hit on the dummy, an Elite (its 50% chance of one more on a Steep Strike only fills it sooner).
static void cardBuffLimit(BuildState& b, const nlohmann::json& card, const std::string& name) {
    static const Re kLimit(R"(^stacks up to (\d+) times?(?:\(s\))?\.?$)", Re::NoCase);
    static const Re kPerStack(R"(for each stack of buff$)", Re::NoCase);
    for (const auto& block : arr(card, "description")) {
        if (!block.is_array() || block.empty() || block[0] != "Buff:") continue;
        std::string limit;
        bool perStack = false;
        for (const auto& l : block) {
            if (!l.is_string()) continue;
            const auto& line = l.get_ref<const std::string&>();
            if (std::smatch m; rxMatch(line, m, kLimit)) limit = m[1].str();
            perStack = perStack || rxSearch(line, kPerStack);
        }
        if (perStack && !limit.empty()) addLine(b, "Skill area buff max stacks " + limit, "Skill: " + name, {.scope = name});
    }
}

// Empower skills whose own damage is worked out. Black Hole's only lands inside it, so with its Euphoria and with the Affliction
// it inflicts (its share of the time is the damage's, Ailments.cpp). Speed Phantom's Euphoria (1.2 s, from a Remnant's explosion)
// is over before the next cast's Remnants explode. ASSUMED: also for the second of its two Remnants.
static void ownEuphoria(BuildState& b, nlohmann::json& text, const std::string& name) {
    if (b.main.is("Black Hole")) {
        static const Re kInflicts(R"(it inflicts ([\d.]+) affliction on the enemy)", Re::NoCase);
        for (const auto& l : text)
            if (std::smatch m; rxSearch(l.get_ref<const std::string&>(), m, kInflicts))
                addLine(b, m[1].str() + " Affliction inflicted per second", "Skill: " + name);
    } else if (b.main.is("Speed Phantom")) {
        nlohmann::json rest = nlohmann::json::array();
        for (const auto& l : text)
            if (l.get_ref<const std::string&>().find("stack(s) of Euphoria,") == std::string::npos) rest.push_back(l);
        text = std::move(rest);
    }
}

// Whether another skill's hits have some of a damage type in them: its weapons' or its card's own, flat added damage that
// reaches it, its conversions and what it gains, as damageTypesDealt (Dirges.cpp) for the skill worked out.
static bool hitsHave(const BuildState& b, const std::vector<Mod>& cardMods, const std::string& name, TagMask tags, DamageType type) {
    EvalContext ctx{tags, 0, &b.config, name, nullptr};
    DamageByType dealt{};
    for (DamageType t : kAllDamageTypeList) {
        ctx.damageTypes = bit(t);
        double max = b.mods.sum(ModType::Base, {"AddedDamageMax"}, ctx);
        if (tags & bit(SkillTag::Attack))
            for (const WeaponStats& w : b.weapons) max += w.damage[index(t)].max;
        else if (const auto own = skillTagFromString(std::string(toString(t))); own && (tags & bit(*own)))
            max += 1.0;
        dealt[index(t)] = {0.0, max};
    }
    ctx.damageTypes = 0;
    std::vector<Conversion> conversions, gains;
    auto take = [&](const Mod& m) {
        if (m.stat != "ConvertDamage" && m.stat != "GainAs") return;
        const auto sep = m.group.find('>');
        const auto from = damageTypeMaskFromString(m.group.substr(0, sep)), to = damageTypeMaskFromString(m.group.substr(sep + 1));
        if (!from || !to) return;
        for (DamageType f : kAllDamageTypeList)
            for (DamageType t : kAllDamageTypeList)
                if ((*from & bit(f)) && *to == bit(t)) (m.stat == "GainAs" ? gains : conversions).push_back({f, t, m.value});
    };
    for (const Mod& m : cardMods) take(m);
    for (const Mod& m : b.mods.mods())
        if (b.mods.applies(m, ctx)) take(m);
    std::vector<DamagePortion> portions = applyConversions(dealt, conversions);
    const std::size_t original = portions.size();
    for (const Conversion& g : gains) addGainedDamage(portions, original, bit(g.from), g.to, g.pct / 100.0);
    return std::ranges::any_of(portions, [&](const DamagePortion& p) { return p.type == type && p.damage.max > 0.0; });
}

// Another active skill's ailments stay on the dummy for the skill being worked out (owner, 2026-10-31: Thunder
// Spike's Numbed and its Glacial Freeze's Frostbite count for Berserking Blade), from its card and its supports.
// As for a main skill, Numbed needs some Lightning in its hits (hitsHave) and Frostbite is taken as inflicted. Its
// other debuffs count too (owner, 2026-11-01: every source of an enemy debuff, not only the main skill's), and its
// Ignite, Wilt and Trauma when it has the chance and base damage for them (its own, or the build's).
// A Spirit Magus' the same, in a passive slot too, where most are (a player's High Voltage on a Thunder Magus, 2026-12-30);
// base damage without "Minion" in its line is yours, not its.
void LoadContext::leavesOnEnemy(const nlohmann::json& card, const std::string& name, int level, TagMask tags) {
    const std::string source = "Skill: " + name;
    const bool passiveMagus = (tags & bit(SkillTag::SpiritMagus)) && (tags & bit(SkillTag::Passive));
    bool numbs = false, frosts = false, noElemental = false;
    std::set<std::string> chance, baseDamage;
    std::vector<Mod> cardMods;
    std::optional<Mod> fervor;
    auto note = [&](const Mod& m) {
        numbs = numbs || m.stat == "InflictNumbedOnLightningHit";
        frosts = frosts || m.stat == "InflictFrostbite";
        noElemental = noElemental || m.stat == "CannotInflictElementalAilments" || m.stat == "CannotInflictFrostbite";
        if (m.stat.starts_with("Inflict") && m.value > 0.0 && m.stat != "InflictFrostbite" &&
            !m.stat.starts_with("InflictNumbed"))
            b.externalDebuffs.insert(m.stat);
        if (m.stat == "FervorSource" && !fervor) fervor = m;
        if (m.stat == "AilmentChance" && m.value > 0.0) chance.insert(m.group);
        if ((m.stat == "AilmentBaseMin" || m.stat == "AilmentFromFlatMin") && m.value > 0.0) baseDamage.insert(m.group);
    };
    for (const auto& l : levelText(card, level))
        for (const Mod& m : parseModLine(l.get<std::string>(), source).mods) {
            note(m);
            cardMods.push_back(m);
        }
    // Escapist's Artificial Moon: the main skill's bombs Paralyze and Slow the dummy for every skill (Escapist.cpp).
    const bool bombs = name == realMain && (tags & bit(SkillTag::Attack)) && (tags & bit(SkillTag::Projectile)) &&
                       !(tags & (bit(SkillTag::Channeled) | bit(SkillTag::Sentry))) &&
                       std::ranges::any_of(b.mods.mods(), [](const Mod& m) { return m.stat == "BombsPerThrow"; });
    for (const Mod& m : b.mods.mods()) {
        if (bombs && m.stat.starts_with("Inflict") &&
            std::ranges::any_of(m.conditions, [](const Condition& c) { return c.flag == "throws bombs"; }))
            b.externalDebuffs.insert(m.stat);
        if (m.skillScope == name) note(m);
        else if (!passiveMagus && m.skillScope.empty() && (m.stat == "AilmentBaseMin" || m.stat == "AilmentFromFlatMin") && m.value > 0.0)
            baseDamage.insert(m.group);
    }
    // Fervor is yours, not the skill's: what Focused Slash or Focused Shot gains on its hits ("Gains Fervor when this skill
    // hits") counts for every skill of yours, as its debuffs on the dummy do. A minion's stays its own.
    if (fervor && !(tags & bit(SkillTag::Summon))) {
        fervor->skillScope.clear();
        fervor->source = source;
        b.mods.add(std::move(*fervor));
    }
    // Two Blizzards' "+10% additional Cold Damage taken" applies once (owner, 2026-12-22: "Two blizzards apply once").
    if (!effectsElsewhere(name)) inflictedDebuffs(b, card, levelText(card, level), name, source);
    if (!noElemental && numbs && ((tags & bit(SkillTag::Lightning)) ||
                                  (!(tags & bit(SkillTag::Summon)) && hitsHave(b, cardMods, name, tags, DamageType::Lightning))))
        b.externalAilments.push_back("Numbed");
    if (!noElemental && frosts) b.externalAilments.push_back("Frostbite");
    // What Mercury Baptism records of it (Rosa.cpp). ASSUMED: of several elements the first, Cold, Fire, Lightning.
    if ((tags & bit(SkillTag::Attack)) && !(tags & bit(SkillTag::Channeled)) && !b.otherAttackDeals)
        for (DamageType t : {DamageType::Cold, DamageType::Fire, DamageType::Lightning})
            if (hitsHave(b, cardMods, name, tags, t)) {
                b.otherAttackDeals = t;
                break;
            }
    for (const auto& [ailment, label] : {std::pair{"ignite", "Ignite"}, {"wilt", "Wilt"}, {"trauma", "Trauma"}})
        if (chance.contains(ailment) && baseDamage.contains(ailment) && !(noElemental && label == std::string("Ignite")))
            b.externalAilments.push_back(label);
}

// Whether a Passive slot that is on holds the skill.
bool LoadContext::inPassiveSlot(const std::string& name) const {
    return std::ranges::any_of(arr(skills, "passive"), [&](const nlohmann::json& p) {
        return p.is_object() && p.value("name", "") == name && p.value("enabled", true);
    });
}

void LoadContext::activeSkillCards() {
    for (const auto& s : arr(skills, "active")) {
        if (!s.is_object() || s.value("name", "").empty()) continue;   // empty skill slot
        const std::string name = s.value("name", "");
        b.activeSkills.push_back(name);
        const nlohmann::json* card = data.skill(name);
        // A Focus skill worked out for its strike stays a Passive skill. So does a Spirit Magus in an Active slot (Iris's
        // base traits): the game's tooltip counts "+1 Passive Skill Level" for it there (owner, 2026-11-07: Lv. 13+5).
        const bool passiveMagus = card && card->value("category", "") == "passive" &&
                                  (cardTags(*card) & bit(SkillTag::SpiritMagus)) && (cardTags(*card) & bit(SkillTag::Summon));
        TagMask tags = (card ? cardTags(*card) : 0) |
                       bit(s.value("passive", false) || passiveMagus ? SkillTag::Passive : SkillTag::Active);
        if (name == realMain) tags |= bit(SkillTag::Main);
        if ((tags & bit(SkillTag::Focus)) && !s.value("passive", false)) b.config.flags.try_emplace("focus skill in active slot", true);
        // Iris puts a Spirit Magus in an Active slot (her base traits): its Origin counts there as in a Passive slot.
        if (card && !effectsElsewhere(name) && (tags & bit(SkillTag::SpiritMagus)) && (tags & bit(SkillTag::Summon)) && !s.value("passive", false)) {
            loadOrigin(b, *card, skillLevel(b, tags, s.value("level", kBaseSkillLevel)), "Origin: " + name);
            copies.push_back({.kind = "origin", .family = card->value("name", name), .name = name, .source = "Origin: " + name,
                              .effectStat = "OriginEffect", .slotted = true, .keepsSupports = true});
        }
        // "The supported skill gains the Cold Tag" (Chromatic Shot: Condensed Cold and its Fire, Lightning and Erosion
        // forms), "now has the Projectile tag" (Whirling Blade), "becomes an Empower Skill", "Removes the Area tag from
        // the supported skill" (owner, 2026-12-04): on the support's card, so read from there. The tag counts for the
        // skill's level ("+3 Cold Skill Level"), every tag-scoped line and which supports fit.
        tags = withSupportTags(data, tags, arr(s, "supports"));
        const int level = s.value("fixed_level", false) ? s.value("level", kBaseSkillLevel)
                                                        : skillLevel(b, tags, s.value("level", kBaseSkillLevel));
        b.skillLevels[name] = level;
        b.skillLevelMakeup[name] = {s.value("level", kBaseSkillLevel), tags, false};
        constexpr TagMask kAttackMobility = bit(SkillTag::Attack) | bit(SkillTag::Mobility);
        b.attackMobility = b.attackMobility || (tags & kAttackMobility) == kAttackMobility;
        // The slot's "Cast by hand" box (owner, 2026-12-04): off, you never cast the skill yourself; an Activation Medium,
        // Preparation or a trigger still does. Its buff, curse and debuffs then come only from those.
        const bool byHand = s.value("hand_cast", true);
        const double preparedAfter = name == b.main.name ? 0.0 : preparedEvery(tags, s);
        const bool otherwiseCast = !mediumOf(arr(s, "supports")).empty() || preparedAfter > 0.0;
        if (byHand && name != b.main.name && (tags & bit(SkillTag::Mobility)) &&
            (!b.mobility || ((tags & bit(SkillTag::Attack)) && !(b.mobility->tags & bit(SkillTag::Attack))))) {
            BuildState::MobilitySkill m{name, tags, 1.0};
            const auto stats = card ? obj(*card, "stats") : nlohmann::json::object();
            if (stats.contains("Cast Speed")) m.castSpeed = std::stod(stats["Cast Speed"].get<std::string>());
            // Its own Movement Speed share line, which the main-skill path reads from the card's lines (BonusShares.cpp).
            if (card)
                for (const auto& l : levelText(*card, std::clamp(level, 1, kBaseSkillLevel)))
                    for (const Mod& mod : parseModLine(l.get<std::string>()).mods)
                        if (mod.stat == "MovementSpeedAttackSpeedShare") {
                            m.movementSpeedShare = mod.value;
                            m.movementSpeedShareCap = mod.group.empty() ? 0.0 : std::stod(mod.group);
                        }
            b.mobility = m;
        }

        // Mana another skill of yours consumes, for what a skill that costs none reads (Valkyrie's Hymn, Buffs.cpp).
        if (name != b.main.name && card && slotUsed(s) && std::atof(obj(*card, "stats").value("Mana Cost", "0").c_str()) > 0.0)
            b.config.flags.try_emplace("another skill costs mana", true);

        ReadLines readLines;   // the main skill's card lines loadMainSkillCard read
        if (name == b.main.name) {
            b.main.tags = tags;
            b.main.level = level;
            // Still Attack and Motionless keep attacking while you stand still (owner, 2026-12-04): with the box off (you
            // never press the button) the skill is still cast by you, as with the box on. ASSUMED: at the same rate.
            // Motionless casts attacks and spells, Still Attack only attacks (owner).
            const std::string medium = mediumOf(arr(s, "supports"));
            const bool standingMedium = medium == "Activation Medium: Motionless" ||
                                        (medium == "Activation Medium: Still Attack" && (tags & bit(SkillTag::Attack)));
            if (!byHand && !standingMedium) b.main.neverByHand = b.main.autoCast = true;
            if (card) {
                loadMainSkillCard(b, *card, readLines);
                shadowTrackingShare(b, *card, name, level);
                cardBuffLimit(b, *card, name);
            }
        }
        // The same Empower Skill, Warcry, Curse, Defensive or Elixir skill in another slot: its effects apply once, from the
        // stronger copy (owner, 2026-12-22; SkillCopies.cpp), so this copy gives nothing; ASSUMED: nor do its supports, as for an aura's second copy.
        const bool givesNothing = card && givesEffects(*card) && effectsElsewhere(name);
        if (givesNothing && name != b.main.name) {
            b.lines.push_back({"Skill: " + name, name, true, true, "inactive: another copy of the skill counts (its effects apply once)"});
            continue;
        }
        nlohmann::json supports = arr(s, "supports");
        // Gear: "Main Skill is supported by Lv. 39 Cataclysm" adds that support to the main skill. It gains level bonuses
        // as a socketed support does (owner, 2026-11-03, tested in game; granted auras do not).
        // "Demolisher Skills are supported by Lv. 35 Quick Return": every skill with that tag (owner, 2026-11-03: with
        // level bonuses). Lonesome's line holds only with one Ring worn.
        for (const Mod& m : b.mods.mods()) {
            const bool forMain = m.stat == "SupportMainSkill" && name == realMain;
            const bool forTag = m.stat == "SupportTaggedSkills" && (tags & m.requiredTags) == m.requiredTags;
            if (!(forMain || forTag) || !b.mods.applies(m, EvalContext{tags, 0, &b.config, name, nullptr})) continue;
            if (const nlohmann::json* sup = data.skill(m.group))
                supports.push_back({{"name", sup->value("name", m.group)}, {"level", static_cast<int>(m.value)}});
        }
        stillAttackWillpower(supports);
        // A Module's card: "This skill summons up to 4 Minions".
        int minions = 1;
        if (card && (tags & bit(SkillTag::Summon))) {
            static const Re kUpTo(R"(summons up to (\d+) minions)", Re::NoCase);
            std::smatch mm;
            for (const auto& block : arr(*card, "description"))
                for (const auto& l : block) {
                    const std::string text = l.is_string() ? l.get<std::string>() : "";
                    if (rxSearch(text, mm, kUpTo)) minions = std::max(minions, std::stoi(mm[1].str()));
                }
            minions = troops(*card, minions);
        }
        loadSupports(b, data, supports, name, name.starts_with("Module:") ? minions : 1);
        if (name == realMain) supportsInTurn(b, data, supports, name, tags);
        // A Synthetic Troop Module's affixes (set in the Skills tab; tlidb hover text in module_affixes.json): what its
        // minions give you and their Infiltration on the enemy count for you, and the minions' own stats count for this
        // skill's troops (SkillDps).
        nlohmann::json moduleAffixes = arr(s, "module_affixes");
        if (moduleAffixes.empty() && data.moduleAffixes.is_object())   // straight from a game import: the log's ids
            for (const auto& id : arr(s, "module_affix_ids"))
                for (auto it = data.moduleAffixes.begin(); it != data.moduleAffixes.end(); ++it)
                    if (it->is_object() && id.is_number() && it->value("id", 0LL) == id.get<long long>())
                        moduleAffixes.push_back(it.key());
        for (const auto& affix : moduleAffixes) {
            const std::string affixName = affix.is_string() ? affix.get<std::string>() : std::string();
            if (affixName.empty()) continue;
            const auto it = data.moduleAffixes.is_object() ? data.moduleAffixes.find(affixName) : data.moduleAffixes.end();
            if (!data.moduleAffixes.is_object() || it == data.moduleAffixes.end()) {
                b.lines.push_back({"Module: " + affixName, affixName, false, false, "unknown Module affix"});
                continue;
            }
            for (const auto& l : arr(*it, "lines")) {
                const std::string line = l.get<std::string>(), n = normalizeText(line);
                const bool forYou = n.find("you and allies") != std::string::npos || n.find("the summoner") != std::string::npos ||
                                    n.find("infiltration") != std::string::npos;
                // The minions' own stats count for this skill's minions (owner, 2026-11-03).
                addLine(b, line, "Module: " + affixName, forYou ? LineOptions{} : LineOptions{.scope = name});
            }
        }

        if (!card) continue;
        const std::string source = "Skill: " + name;
        if (name != b.main.name && !(tags & bit(SkillTag::Curse)) && (byHand || otherwiseCast))
            leavesOnEnemy(*card, name, level, tags);
        if (name == b.main.name) {
            // "Gains a buff when casting this skill:" heads the next line (the buff): read them as one. Wilting Beam's
            // "Cooldown: 1.25s." belongs to its "Reaps ..." line above it.
            static const Re kCardCooldown(R"(^\s*cooldown: ?[\d.]+ ?s\.?\s*$)", Re::NoCase);
            nlohmann::json text = nlohmann::json::array();
            for (const auto& l : levelText(*card, level)) {
                const std::string line = l.get<std::string>();
                if (!text.empty() && (normalizeText(text.back().get<std::string>()) == "gains a buff when casting this skill:" ||
                                      (rxMatch(line, kCardCooldown) &&
                                       normalizeText(text.back().get<std::string>()).starts_with("reaps "))))
                    text.back() = text.back().get<std::string>() + " " + line;
                else text.push_back(line);
            }
            ownEuphoria(b, text, name);
            const std::set<std::string> debuffs = inflictedDebuffs(b, *card, text, name, source);
            if (!debuffs.empty()) {
                nlohmann::json rest = nlohmann::json::array();
                for (const auto& l : text)
                    if (!debuffs.contains(lineShape(l.get<std::string>()))) rest.push_back(l);
                text = std::move(rest);
            }
            if (givesNothing) dropEffectLines(text, *card, level, name, tags, supports);
            const std::size_t firstLine = b.lines.size();
            // A Focus skill worked out for its strike sits in its Passive slot too, which loads its buff and its own lines
            // (loadFocus): once, not here again.
            if (!(tags & bit(SkillTag::Focus)) || !inPassiveSlot(name)) addLines(b, text, source, {.scope = name});
            markReadLines(b, firstLine, readLines);
        } else if ((tags & bit(SkillTag::Curse)) &&
                   (byHand || otherwiseCast || std::ranges::find(b.curseTimings, name, &BuildState::CurseTiming::name) != b.curseTimings.end())) {
            // Curses: their enemy debuff scales with Curse Effect.
            addLines(b, levelText(*card, level), source,
                     {.scope = name, .effectStat = "CurseEffect", .effectScope = name});
            b.config.flags["cursed"] = true;
            b.installedCurses.push_back(name);
            if (preparedAfter > 0.0) {   // renewed as by the Preparation support (SkillDps.cpp curseUptime)
                Mod every{};
                every.stat = "PrepareInterval";
                every.type = ModType::Base;
                every.value = preparedAfter;
                every.skillScope = name;
                every.source = "Pungent Stimulant Salt";
                b.mods.add(std::move(every));
            }
            {
                static const Re kLasts(R"(lasts ([\d.]+) ?s)", Re::NoCase);
                BuildState::CurseTiming timing{name, tags};
                std::smatch m;
                for (const auto& l : levelText(*card, level)) {
                    const std::string line = l.get<std::string>();
                    if (rxSearch(line, m, kLasts)) timing.duration = std::stod(m[1].str());
                }
                if (card->contains("stats") && (*card)["stats"].contains("Cooldown"))
                    timing.cooldown = std::atof((*card)["stats"]["Cooldown"].get<std::string>().c_str());
                // Terrain of Malice: "CD of the supported skill is changed to 8s" (curses' own is 0.5 s: owner, 2026-12-03).
                if (instantCast(supports)) timing.cooldown = 8.0;
                timing.medium = mediumOf(supports);
                if (!timing.medium.empty()) timing.by = BuildState::CurseTiming::By::Medium;
                // Also triggered by a line (loaded before): one of the two counts (strongestCopies), listed first for a tie.
                if (std::ranges::find(b.curseTimings, name, &BuildState::CurseTiming::name) == b.curseTimings.end()) {
                    b.curseTimings.push_back(std::move(timing));
                } else {
                    slottedCurses.push_back(std::move(timing));
                    copies.insert(copies.begin(), {.kind = "curse", .family = name, .name = name, .source = source, .effectStat = "CurseEffect",
                                                   .slotted = true, .share = byHand || otherwiseCast ? 1.0 : 0.0});
                }
            }
            if (std::ranges::find(b.curses, name) == b.curses.end()) b.curses.push_back(name);
        } else if (tags & bit(SkillTag::Empower)) {
            EmpowerBuff buff = readEmpower(*card, level, name, tags);
            if (const std::string cost = obj(*card, "stats").value("Mana Cost", ""); cost.ends_with('%') && costsLifeInstead(*card)) {
                buff.costsLife = std::atof(cost.c_str());
                for (const auto& sup : supports)
                    if (sup.is_object() && !sup.value("name", "").empty())
                        buff.costsLife *= percentStat(data.skill(sup.value("name", "")), "Mana Cost Multiplier", 100.0) / 100.0;
            }
            handCastOf(buff, *card, supports);
            buff.minInterval = std::max(buff.minInterval, preparedAfter);
            if (!buff.lines.empty() && (byHand || !buff.handCast || preparedAfter > 0.0)) empowerBuffs.push_back(std::move(buff));
            b.installedEmpowers.push_back(name);
        } else if ((tags & bit(SkillTag::Warcry)) && name != b.main.name) {
            // A Warcry's buff: its stacks count the enemies it affects, the dummy's 5 plus "+N to the minimum number
            // of enemies affected by Warcry" (owner, 2026-10-30).
            EmpowerBuff buff = readEmpower(*card, level, name, tags);
            buff.warcry = true;
            handCastOf(buff, *card, supports);
            static const Re kEach(R"(\b((?:for each|per) enemy affected)\b)", Re::NoCase);
            for (auto& l : buff.lines) l = rxReplace(l.get<std::string>(), kEach, "$1 by warcry");
            static const Re kHeals(R"(gains restoration: restores ([\d.]+) life within ([\d.]+) ?s)", Re::NoCase);
            std::smatch heal;
            for (const auto& l : levelText(*card, level))
                if (const std::string line = l.is_string() ? l.get<std::string>() : ""; rxSearch(line, heal, kHeals)) {
                    buff.restoresLife = std::stod(heal[1].str());
                    buff.restoresWithin = std::stod(heal[2].str());
                    buff.restoresOn = restoresOn(supports, 100.0);
                }
            if (!buff.lines.empty() && (byHand || !buff.handCast)) empowerBuffs.push_back(std::move(buff));
        } else if (defensiveCard(*card) && name != b.main.name && (byHand || otherwiseCast)) {
            if (EmpowerBuff buff = readDefensive(*card, level, name, tags, supports); !buff.lines.empty())
                empowerBuffs.push_back(std::move(buff));
        }
    }
}

// The main skill's card lines without its buff or curse, which another copy gives (owner, 2026-12-22): its damage stays.
void LoadContext::dropEffectLines(nlohmann::json& text, const nlohmann::json& card, int level, const std::string& name, TagMask tags,
                                  const nlohmann::json& supports) {
    static const Re kWhile(R"( while the (?:supported )?skill lasts)", Re::NoCase);   // readDefensive takes it off
    std::set<std::string> effects;
    for (const nlohmann::json& lines : {readEmpower(card, level, name, tags).lines, readDefensive(card, level, name, tags, supports).lines})
        for (const auto& l : lines) effects.insert(l.get<std::string>());
    nlohmann::json rest = nlohmann::json::array();
    for (const auto& l : text)
        if (!(tags & bit(SkillTag::Curse)) && !effects.contains(l.get<std::string>()) &&
            !effects.contains(rxReplace(l.get<std::string>(), kWhile, "")))
            rest.push_back(l);
    text = std::move(rest);
}

// Defensive skills (owner, 2026-12-07): no damage, but their defensive effect works, up for duration / cooldown like
// an Empower buff (empowerUptime). Frost Shield's card: "Casts the skill and gains defensive effect:", the lines "...
// while the skill lasts", "Lasts 5s." Their supports' "while the supported skill lasts" lines (Mighty Bulwark, Dulled
// Edge) go with it. They take no cast time from the main skill (no damage, owner). A Medium that fires when Energy
// Shield is low fires on cooldown (owner, 2026-12-07, for a build with no Energy Shield; the dummy never lowers it, and
// Activation Medium rulings put defensive triggers on cooldown).
LoadContext::EmpowerBuff LoadContext::readDefensive(const nlohmann::json& card, int level, const std::string& name, TagMask tags,
                                                    const nlohmann::json& supports) {
    EmpowerBuff buff{name, tags, nlohmann::json::array(), 0.0, 0.0};
    buff.defensive = true;
    // Safeguard Ring's is its Sentry's, on you inside its field; Stoneskin's heading says what the lines under it do.
    static const Re kHeading(R"(^(?:casts the skill and gains (?:a )?defensive effect(?:: absorbs absorb [\d.]+% damage taken\. cannot absorb damage over time\.)?|the safeguard sentry grants defensive effect to allies):?$)", Re::NoCase);
    static const Re kLasts(R"(^(?:the sentry )?lasts ([\d.]+) ?s\.?$)", Re::NoCase);
    static const Re kWhile(R"( (?:while the (?:supported )?skill|as the buff) lasts)", Re::NoCase);
    bool in = false;
    std::smatch m;
    // Defensive Buffer's card has no level text: its description's block with the heading.
    nlohmann::json text = levelText(card, level);
    auto headed = [&](const nlohmann::json& lines) {
        return std::ranges::any_of(lines, [](const nlohmann::json& l) { return l.is_string() && rxMatch(l.get<std::string>(), kHeading); });
    };
    if (!headed(text))
        for (const auto& block : arr(card, "description"))
            if (block.is_array() && headed(block)) text = block;
    for (const auto& l : text) {
        const std::string line = l.is_string() ? l.get<std::string>() : "";
        if (rxMatch(line, kHeading)) in = true;
        else if (rxMatch(line, m, kLasts)) {
            buff.duration = std::stod(m[1].str());
            in = false;
        } else if (in && line.ends_with(":")) in = false;
        else if (in) buff.lines.push_back(rxReplace(line, kWhile, ""));
    }
    const nlohmann::json& stats = obj(card, "stats");
    if (stats.contains("Cooldown") && stats["Cooldown"].is_string()) buff.cooldown = std::atof(stats["Cooldown"].get<std::string>().c_str());
    buff.ownLines = buff.lines.size();
    for (const auto& sup : supports) {
        const nlohmann::json* supCard = sup.is_object() ? data.skill(sup.value("name", "")) : nullptr;
        if (!supCard) continue;
        const int supLevel = sup.value("fixed_level", false) ? sup.value("level", kBaseSkillLevel)
                                                             : skillLevel(b, bit(SkillTag::Support) | cardTags(*supCard), sup.value("level", kBaseSkillLevel));
        // Resilient has no level table: its lines are the second block of its description.
        const nlohmann::json& blocks = arr(*supCard, "description");
        const bool fixed = arr(*supCard, "levels").empty() && blocks.size() >= 2 && blocks[1].is_array();
        for (const auto& l : fixed ? blocks[1] : levelText(*supCard, supLevel))
            if (l.is_string() && rxSearch(l.get<std::string>(), kWhile))
                buff.lines.push_back(rxReplace(l.get<std::string>(), kWhile, ""));
    }
    buff.medium = mediumOf(supports);
    return buff;
}

void LoadContext::mainSkillTags() {
    {
        // Kragol's Roar counts each different Warcry; Mad Doctor's Silver-Plated Lung (owner, 2026-11-06) averages its effect,
        // which falls evenly to 0, over the Defensive Skill's cooldown. ASSUMED: the shortest one, cast whenever ready.
        std::set<std::string> warcries;
        double defensiveCooldown = 0.0;
        // Keen Intellect: "For every Active Empower / Curse / Defensive / Mobility Skill equipped" counts the enabled skills
        // in the active slots with that tag, the main skill too (Config "active defensive skill equipped" etc. sets it).
        std::map<std::string, double> activeKinds;
        std::set<std::string> equipped;
        for (const auto& s : arr(skills, "active")) {
            if (!s.is_object()) continue;
            const std::string name = s.value("name", "");
            const nlohmann::json* card = data.skill(name);
            if (!card || !s.value("enabled", true)) continue;
            const TagMask tags = cardTags(*card);
            if (tags & bit(SkillTag::Warcry)) warcries.insert(std::string(baseSkillName(name)));
            const nlohmann::json& tagNames = arr(*card, "tags");
            // Two copies of an Empower Skill count as one (owner, 2026-12-22: "using one then using the other would override
            // the first one"). ASSUMED: so do a Curse's and a Defensive Skill's, whose effects apply once too, while two
            // copies of a Mobility Skill count as two.
            const bool counted = !equipped.insert(std::string(baseSkillName(name))).second;
            for (const char* kind : {"Empower", "Curse", "Defensive", "Mobility"})
                if (std::ranges::find(tagNames, nlohmann::json(kind)) != tagNames.end() && (!counted || kind == std::string_view("Mobility")))
                    activeKinds["active " + normalizeText(kind) + " skill equipped"] += 1.0;
            // Enamor: "For every Attack Skill equipped in a non-Main Skill slot".
            if (name != b.main.name)
                for (const char* kind : {"Attack", "Spell", "Mobility", "Defensive", "Restoration"})
                    if (std::ranges::find(tagNames, nlohmann::json(kind)) != tagNames.end())
                        b.config.vars[normalizeText(kind) + " skill equipped in a non-main skill slot"] += 1.0;
            if (std::ranges::find(tagNames, nlohmann::json("Defensive")) == tagNames.end()) continue;
            const EvalContext own{tags, 0, &b.config, name, nullptr};
            const nlohmann::json& stats = obj(*card, "stats");
            const double cooldown = (stats.contains("Cooldown") ? std::atof(stats["Cooldown"].get<std::string>().c_str()) : 0.0) /
                                    ((1.0 + b.mods.sum(ModType::Increased, {"CooldownRecoverySpeed"}, own) / 100.0) *
                                     b.mods.more({"CooldownRecoverySpeed"}, own));
            if (cooldown > 0.0 && (defensiveCooldown <= 0.0 || cooldown < defensiveCooldown)) defensiveCooldown = cooldown;
        }
        b.config.vars.try_emplace("different warcries cast", static_cast<double>(warcries.size()));
        for (const auto& [var, count] : activeKinds) b.config.vars.try_emplace(var, count);
        if (defensiveCooldown > 0.0) {
            std::vector<Mod> falling;
            for (const Mod& line : b.mods.mods()) {
                if (line.stat != "DefensiveCastEffect") continue;
                const double fades = std::stod(line.group);
                const double average = defensiveCooldown >= fades ? fades / (2.0 * defensiveCooldown) : 1.0 - defensiveCooldown / (2.0 * fades);
                for (const char* stat : {"EmpowerEffect", "ElixirEffect"}) {
                    Mod m;
                    m.stat = stat;
                    m.type = ModType::Increased;
                    m.value = line.value * average;
                    m.source = line.source;
                    falling.push_back(std::move(m));
                }
            }
            for (Mod& m : falling) b.mods.add(std::move(m));
        }
    }
    if (b.main.clockworkCore) b.main.tags |= bit(SkillTag::Tangle) | bit(SkillTag::ClockworkCore);
    if (b.main.spellTangle) b.main.tags |= bit(SkillTag::Tangle);
}

// An Ingredient's base effect "(not affected by the effects of Elixir Skills)" (Licorice Tincture Blend's Special
// Ingredients): its sentences as lines of their own, up while the Elixir Effect is, with no Elixir Skill Effect on them.
// ASSUMED: up for the Elixir Effect's uptime, as the other base effects.
static void fixedIngredient(BuildState& b, BuildState::ElixirSkill& e, const std::string& source, const std::string& text) {
    std::string rest = text.substr(text.find(':') + 2);
    if (const auto cut = rest.find(" (not affected by the effects of Elixir Skills)"); cut != std::string::npos) rest.resize(cut);
    static const Re kSpacedPlus(R"(\+ (\d))");
    rest = rxReplace(rest, kSpacedPlus, "+$1");   // "+ 5% additional damage" (tlidb's spacing)
    for (std::size_t from = 0; from < rest.size();) {
        std::size_t to = rest.find(". ", from);
        // "dealing True Damage equal to 6 of their Max Life" keeps no number-ending sentence apart; split on ". " only.
        std::string line = rest.substr(from, to == std::string::npos ? std::string::npos : to - from);
        from = to == std::string::npos ? rest.size() : to + 2;
        if (line.empty()) continue;
        ParseResult pr = parseModLine(line, source);
        b.lines.push_back({source, line, pr.ok, pr.inert, pr.error});
        if (pr.ok) e.fixedEffects.insert(e.fixedEffects.end(), pr.mods.begin(), pr.mods.end());
    }
}

// The Ingredients in a Scent Bottle: those picked, or with Sage's revival affix Omni-Elixir Side Effect ("Adds the unselected
// Ingredient effects to Scent Bottles, and the selected Ingredients and their effects will no longer take effect") every other
// one its traits offer that bottle: Damage and Defense ones for the Basic, Special ones for the Special. ASSUMED: Functional
// ones (Pungent Stimulant Salt's, for any bottle) follow the same rule.
static nlohmann::json bottleIngredients(const BuildState& b, const nlohmann::json* tree, const nlohmann::json& traits,
                                        const nlohmann::json& picked, bool special) {
    if (!tree || std::ranges::none_of(b.mods.mods(), [](const Mod& m) { return m.stat == "UnselectedIngredients"; })) return picked;
    std::set<std::string> taken;
    for (const auto& ing : picked)
        if (ing.is_string()) taken.insert(looseKey(ing.get<std::string>()));
    nlohmann::json out = nlohmann::json::array();
    for (const auto& node : arr(*tree, "nodes")) {
        const auto& have = arr(traits, "nodes");
        const auto want = std::ranges::find_if(have, [&](const auto& w) { return w.value("name", "") == node.value("name", ""); });
        if (want == have.end()) continue;
        for (const auto& lv : arr(node, "levels")) {
            if (lv.value("level", 0) != want->value("level", 1)) continue;
            for (const auto& ing : arr(lv, "ingredients")) {
                const std::string kind = ing.value("kind", ""), name = ing.value("name", "");
                const bool fits = kind == "Functional Ingredient" || (kind == "Special Ingredient") == special;
                if (fits && !taken.contains(looseKey(name))) out.push_back(name);
            }
        }
    }
    return out;
}

void LoadContext::elixirSkills() {
    // Elixir skills (Sage, owner 2026-10-28): the Elixir Effect's lines and, for the Basic Scent Bottle's skill, its
    // Ingredients (kept in the build: the game log does not record them), read at the trait levels the build has.
    {
        const nlohmann::json& traits = obj(build, "traits");
        const nlohmann::json* tree = data.traitTree(traits.value("tree", ""));
        auto ingredientText = [&](const std::string& ingredient) -> std::string {
            if (!tree) return {};
            for (const auto& node : (*tree)["nodes"]) {
                int level = 0;
                for (const auto& want : arr(traits, "nodes"))
                    if (want.value("name", "") == node.value("name", "")) level = want.value("level", 1);
                if (level == 0) continue;
                for (const auto& lv : node["levels"])
                    if (lv.value("level", 0) == level)
                        for (const auto& ing : arr(lv, "ingredients"))
                            if (looseKey(ing.value("name", "")) == looseKey(ingredient)) return ing.value("text", "");
            }
            return {};
        };
        int bottleSlot = 0, specialSlot = 0;
        for (const Mod& m : b.mods.mods()) {
            if (m.stat == "ScentBottleSlot") bottleSlot = static_cast<int>(m.value);
            if (m.stat == "SpecialScentBottleSlot") specialSlot = static_cast<int>(m.value);
        }
        static const Re kLasts(R"(^lasts(?: for)? \+?(\d+(?:\.\d+)?) ?s$)");
        static const Re kSpore(
            R"(^\+?(\d+(?:\.\d+)?)% additional damage taken by enemies within [\d.]+ ?m when casting this skill\. stacks up to (\d+) times?\. lasts for (\d+(?:\.\d+)?) ?s$)");
        static const Re kHusk(R"(^this skill gains (\d+(?:\.\d+)?) charging progress on critical strike\. interval: (\d+(?:\.\d+)?) ?s.*$)");
        static const Re kLeaf(R"(^when reaping, this skill gains (\d+(?:\.\d+)?) charging progress\. interval: (\d+(?:\.\d+)?) ?s.*$)");
        static const Re kTumbleweed(
            R"(^for every (\d+(?:\.\d+)?) ?m moved, this skill gains (\d+(?:\.\d+)?) charging progress\. interval: (\d+(?:\.\d+)?) ?s.*$)");
        // Memory of Origin (owner, 2026-12-07): "+80% additional Ingredient Effect applied to Basic Scent Bottle" scales
        // every one of its Ingredients, those "not affected by the effects of Elixir Skills" too (it is not an Elixir
        // effect). ASSUMED: the effect's values only, not its intervals, durations or stack caps.
        double ingredientScale = 1.0;
        for (const Mod& m : b.mods.mods())
            if (m.stat == "IngredientEffect" && m.type == ModType::Additional) ingredientScale *= 1.0 + m.value / 100.0;
        const auto& active = arr(skills, "active");
        for (std::size_t i = 0; i < active.size(); ++i) {
            const auto& entry = active[i];
            if (!entry.is_object()) continue;
            const std::string name = entry.value("name", "");
            const nlohmann::json* card = data.skill(name);
            static constexpr const char* kSlots[] = {"first", "second", "third", "fourth", "fifth"};
            if (card && i < std::size(kSlots) && entry.value("enabled", true) && (cardTags(*card) & bit(SkillTag::Restoration)))   // Enamor
                b.config.flags.try_emplace(std::string("restoration skill in the ") + kSlots[i] + " slot", true);
            if (card && i < std::size(kSlots) && entry.value("enabled", true) && defensiveCard(*card))
                b.config.flags.try_emplace(std::string("defensive skill in the ") + kSlots[i] + " slot", true);
            if (!card || !(cardTags(*card) & bit(SkillTag::Elixir)) || effectsElsewhere(name)) continue;
            // Its slot's "Cast by hand" box off (owner, 2026-12-04): only a Medium casts it.
            if (!entry.value("hand_cast", true) && mediumOf(arr(entry, "supports")).empty()) continue;
            BuildState::ElixirSkill e;
            e.name = name;
            e.tags = cardTags(*card);
            e.scentBottle = bottleSlot == static_cast<int>(i) + 1;
            e.specialBottle = specialSlot == static_cast<int>(i) + 1;
            if (const auto& stats = obj(*card, "stats"); stats.contains("Cooldown")) {
                static const Re kNumber(R"((\d+(?:\.\d+)?))");
                const std::string cd = stats["Cooldown"].get<std::string>();
                if (std::smatch cm; rxSearch(cd, cm, kNumber)) e.cooldown = std::stod(cm[1].str());
            }
            const std::string source = "Elixir: " + name;
            auto addEffect = [&](const std::string& line) {
                ParseResult pr = parseModLine(line, source);
                b.lines.push_back({source, line, pr.ok, pr.inert, pr.error});
                if (pr.ok) e.effects.insert(e.effects.end(), pr.mods.begin(), pr.mods.end());
            };
            bool inEffect = false;
            // At the gem's level plus "+X Skill Level" lines that reach it (Mia's Fallen Starlight, "+2 to All Skills' Levels": level 22, owner).
            for (const auto& l : levelText(*card, skillLevel(b, e.tags, entry.value("level", kBaseSkillLevel)))) {
                const std::string line = normalizeText(l.get<std::string>());
                std::smatch m;
                static const Re kHeals(R"(^restores ([\d.]+)% max life within ([\d.]+) ?s$)");
                if (rxMatch(line, m, kHeals)) {
                    e.restoresLife = std::stod(m[1].str());
                    e.restoresWithin = std::stod(m[2].str());
                    e.restoresOn = restoresOn(arr(entry, "supports"), 35.0);
                }
                static const Re kGivesMana(R"(^restores ([\d.]+)(% max)? mana (?:with)?in ([\d.]+) ?s$)");
                if (rxMatch(line, m, kGivesMana)) {
                    (m[2].matched ? e.restoresMana : e.restoresManaFlat) = std::stod(m[1].str());
                    e.restoresWithin = std::stod(m[3].str());
                }
                if (line == "casts this skill and gains an elixir effect:") inEffect = true;
                else if (rxMatch(line, m, kLasts)) {
                    e.duration = std::stod(m[1].str());
                    inEffect = false;
                } else if (inEffect) addEffect(l.get<std::string>());
            }
            if (e.scentBottle || e.specialBottle)
                for (const auto& ing : bottleIngredients(b, tree, traits, arr(entry, "ingredients"), e.specialBottle)) {
                    const std::string ingName = ing.is_string() ? ing.get<std::string>() : std::string();
                    if (ingName.empty()) continue;   // an empty Ingredient slot
                    std::string text = ingredientText(ingName);
                    if (text.empty()) {
                        b.lines.push_back({source, "Ingredient: " + ingName, false, false, "not an Ingredient of the build's traits"});
                        continue;
                    }
                    static const std::string kBase = "this skill gains an additional base effect: ";
                    std::string norm = normalizeText(text);
                    const std::string rest = norm.starts_with(kBase) ? norm.substr(kBase.size()) : std::string();
                    std::smatch m;
                    const double k = e.scentBottle ? ingredientScale : 1.0;
                    const std::size_t effectsBefore = e.effects.size(), fixedBefore = e.fixedEffects.size();
                    if (rxMatch(norm, m, kTumbleweed)) {
                        e.moveMetres = std::stod(m[1].str());
                        e.moveProgress = std::stod(m[2].str()) * k;
                        e.moveInterval = std::stod(m[3].str());
                        b.lines.push_back({source + " (" + ingName + ")", text, true, false, ""});
                    } else if (rxMatch(norm, m, kHusk)) {
                        e.huskProgress = std::stod(m[1].str()) * k;
                        e.huskInterval = std::stod(m[2].str());
                        b.lines.push_back({source + " (" + ingName + ")", text, true, false, ""});
                    } else if (rxMatch(norm, m, kLeaf)) {
                        e.leafProgress = std::stod(m[1].str()) * k;
                        e.leafInterval = std::stod(m[2].str());
                        b.lines.push_back({source + " (" + ingName + ")", text, true, false, ""});
                    } else if (!rest.empty() && rxMatch(rest, m, kSpore)) {
                        e.sporeValue = std::stod(m[1].str()) * k;
                        e.sporeStacks = std::stod(m[2].str());
                        e.sporeDuration = std::stod(m[3].str());
                        b.lines.push_back({source + " (" + ingName + ")", text, true, false, ""});
                    } else if (norm.starts_with(kBase) && norm.find("not affected by the effects of elixir skills") == std::string::npos) {
                        // Any other base effect is part of the Elixir Effect.
                        addEffect(text.substr(text.find(':') + 2));
                    } else if (norm.starts_with(kBase)) {
                        fixedIngredient(b, e, source + " (" + ingName + ")", text);
                    } else {
                        b.lines.push_back({source + " (" + ingName + ")", text, false, false, "this Ingredient is not modelled yet"});
                    }
                    for (std::size_t j = effectsBefore; j < e.effects.size(); ++j) e.effects[j].value *= k;
                    for (std::size_t j = fixedBefore; j < e.fixedEffects.size(); ++j) e.fixedEffects[j].value *= k;
                }
            b.elixirs.push_back(std::move(e));
        }
    }
}

void LoadContext::passiveSkills() {
    // Headless Crown (owner, 2026-11-03): "The first 2 / last 2 / All Passive Skill slots are supported by Lv. 40
    // Precise: Restrain", by the Skills tab's slot order, with level bonuses.
    const nlohmann::json& passiveSlots = arr(skills, "passive");
    std::vector<nlohmann::json> slotSupports(passiveSlots.size(), nlohmann::json::array());
    for (const Mod& m : b.mods.mods()) {
        if (m.stat != "SupportPassiveSlots") continue;
        const auto bar = m.group.find('|');
        const std::string which = m.group.substr(0, bar);
        const nlohmann::json* sup = data.skill(m.group.substr(bar + 1));
        if (!sup) continue;
        const std::size_t n = passiveSlots.size() - static_cast<std::size_t>(std::ranges::count_if(passiveSlots, [](const nlohmann::json& p) {
            return p.is_object() && p.value("active_slot", false);   // these sit in Active slots (focusInActiveSlots), listed last
        }));
        std::size_t from = 0, to = n;
        if (which.starts_with("first ")) to = std::min<std::size_t>(n, std::stoul(which.substr(6)));
        else if (which.starts_with("last ")) from = n - std::min<std::size_t>(n, std::stoul(which.substr(5)));
        for (std::size_t i = from; i < to; ++i)
            slotSupports[i].push_back({{"name", sup->value("name", m.group)}, {"level", static_cast<int>(m.value)}});
    }
    // Skills granted by items ("You have a Lv. 20 Precise Spell Amplification") keep their fixed level (owner,
    // 2026-11-03, tested in game: level bonuses do not reach them, unlike gear-granted supports).
    // "You have a Lv. 22 Spell Amplification when at Full Mana": the aura's lines keep the condition. ASSUMED: it still
    // counts toward "affected by N Auras".
    std::vector<std::tuple<std::string, int, std::vector<Condition>>> granted;
    for (const Mod& m : b.mods.mods())
        if (m.stat == "GrantSkill") granted.emplace_back(m.group, static_cast<int>(m.value), m.conditions);
    // The same aura twice (owner, 2026-11-22: a slotted Precise: Cruelty and Lone Walker's Boots' one) counts once, the
    // stronger copy. Supports reach an aura by its name, so the copies differ by level: the highest wins, a slotted one
    // on a tie; a slotted copy that loses is left out with its supports.
    // A skill and its Precise version are one (owner, 2026-11-22: Precise: Cruelty and Cruelty cannot be on together).
    auto cardName = [&](const std::string& name) {
        const nlohmann::json* card = data.skill(name);
        return skillFamily(data.skills, card ? card->value("name", name) : name);
    };
    // Copies under different conditions are each one copy (GRosa2_Mana, 2026-12-04: Phantom's "Lv. 20 Spell Amplification
    // when at Full Mana" and Compensatory Life's "Lv. 28 ... when not at Full Mana"): the strongest of each condition loads
    // with its condition, and the aura counts once toward "affected by N Auras".
    auto conditionKey = [](const std::vector<Condition>& conditions) {
        std::string key;
        for (const Condition& c : conditions)
            key += std::format("{}{}|{}>={};", c.negate ? "!" : "", c.flag, c.var, c.atLeast);
        return key;
    };
    std::map<std::string, int> bestByCondition;   // card name + conditions -> the highest granted level
    for (const auto& [name, level, conditions] : granted) {
        int& best = bestByCondition.try_emplace(cardName(name) + "#" + conditionKey(conditions), level).first->second;
        best = std::max(best, level);
    }
    std::set<std::string> countedAuras;
    std::map<std::string, std::string> slottedFamily;   // card name -> the passive skill that has it
    std::size_t passiveIndex = 0;
    for (nlohmann::json p : passiveSlots) {
        const std::size_t slot = passiveIndex++;
        if (!p.is_object() || p.value("name", "").empty()) continue;   // empty skill slot
        if (!slotSupports[slot].empty()) {
            if (!p["supports"].is_array()) p["supports"] = nlohmann::json::array();
            for (const auto& sup : slotSupports[slot]) p["supports"].push_back(sup);
        }
        const std::string name = p.value("name", "");
        const nlohmann::json* card = data.skill(name);
        // Passive skills are tagged Passive, not Active: "+X Active Skill Level" does not reach them (owner).
        TagMask tags = (card ? cardTags(*card) : 0) | bit(SkillTag::Passive);
        const bool mainFocus = name == realMain && p.value("active_slot", false);
        if (mainFocus) tags |= bit(SkillTag::Main);
        b.skillLevels[name] = skillLevel(b, tags, p.value("level", kBaseSkillLevel));
        b.skillLevelMakeup[name] = {p.value("level", kBaseSkillLevel), tags, false};
        if (!p.value("enabled", true)) continue;
        if (const auto [at, fresh] = slottedFamily.try_emplace(cardName(name), name); !fresh) {
            b.lines.push_back({"Passive: " + name, name, true, true, "inactive: " + at->second + " is slotted (only one of the two applies)"});
            continue;
        }
        if (const double sealed = percentStat(card, "Sealed Mana", 0.0); sealed > 0.0) {
            std::vector<double> multipliers;
            for (const auto& sup : arr(p, "supports"))
                if (sup.is_object() && !sup.value("name", "").empty())
                    multipliers.push_back(percentStat(data.skill(sup.value("name", "")), "Mana Cost Multiplier", 100.0) / 100.0);
            b.sealedSkills.push_back({card ? card->value("name", name) : name, tags, sealed, multipliers});
        }
        const int level = skillLevel(b, tags, p.value("level", kBaseSkillLevel));
        if (card && (tags & bit(SkillTag::Focus))) {
            b.config.flags.try_emplace(p.value("active_slot", false) ? "focus skill in active slot" : "focus skill in passive slot", true);
            loadFocus(b, *card, level, "Focus: " + name);
            copies.push_back({.kind = "focus", .family = cardName(name), .name = name, .source = "Focus: " + name, .effectStat = "FocusEffect",
                              .slotted = true, .keepsSupports = true});
            if (auto strike = focusStrike(*card, level)) focusPassives.push_back({p, level, *strike});
            // Worked out for its strike (below), its supports come with it as the skill's.
            if (card->value("name", name) == b.main.name && std::ranges::any_of(arr(skills, "active"), [&](const nlohmann::json& s) {
                    return s.is_object() && s.value("name", "") == name;
                })) continue;
            if (mainFocus) {   // gear's "Main Skill is supported by ...", as an Active slot's main skill (activeSkillCards)
                if (!p.contains("supports") || !p["supports"].is_array()) p["supports"] = nlohmann::json::array();
                for (const Mod& m : b.mods.mods())
                    if (m.stat == "SupportMainSkill" && b.mods.applies(m, EvalContext{tags, 0, &b.config, name, nullptr}))
                        if (const nlohmann::json* sup = data.skill(m.group))
                            p["supports"].push_back({{"name", sup->value("name", m.group)}, {"level", static_cast<int>(m.value)}});
            }
        } else if (loadAura(b, data, name, level, "Aura: " + name)) {
            // Against an item's copy the stronger counts (strongestCopies), with its supports.
            copies.push_back({.kind = "aura", .family = cardName(name), .name = card->value("name", name), .source = "Aura: " + name, .slotted = true});
            countedAuras.insert(cardName(name));
            ++auras;
        }
        if (card && arr(*card, "tags").dump().find("Spirit Magus") != std::string::npos) {
            b.config.flags.try_emplace("affected by origin of spirit magus", true);
            if (const std::string flag = originFlag(card->value("name", name)); !flag.empty()) b.config.flags.try_emplace(flag, true);
            copies.push_back({.kind = "origin", .family = card->value("name", name), .name = card->value("name", name), .source = "Aura: " + name,
                              .effectStat = "OriginEffect", .slotted = true, .keepsSupports = true});
            // Worked out for its damage (Full DPS), its supports come with it as the skill's.
            if (card->value("name", name) == b.main.name) continue;
        }
        loadSupports(b, data, arr(p, "supports"), card ? card->value("name", name) : name);
        if (card && (tags & bit(SkillTag::SpiritMagus)) && (tags & bit(SkillTag::Summon))) leavesOnEnemy(*card, card->value("name", name), level, tags);
    }
    // Granted Focus buffs and Spirit Magus Origins (owner, 2026-11-03): the card's buff (no strikes) or Origin lines at
    // the line's level, which stays fixed like a granted skill's.
    // Each once, at its highest level.
    std::map<std::string, int> grantedFocus, grantedOrigins;
    for (const Mod& m : b.mods.mods()) {
        if (m.stat != "GrantFocusBuff" && m.stat != "GrantOrigin") continue;
        int& level = (m.stat == "GrantOrigin" ? grantedOrigins : grantedFocus)[m.group];
        level = std::max(level, static_cast<int>(m.value));
    }
    for (const auto& [name, level] : grantedFocus) {
        if (const nlohmann::json* card = data.skill(name)) {
            loadFocus(b, *card, level, "Granted: " + name + " Buff", true);
            copies.push_back({.kind = "focus", .family = cardName(name), .name = name, .source = "Granted: " + name + " Buff", .effectStat = "FocusEffect"});
        }
        else b.lines.push_back({"Granted", name + " Buff", false, false, "unknown Focus skill"});
    }
    for (const auto& [name, level] : grantedOrigins) {
        if (const nlohmann::json* card = data.skill(name)) {
            const std::string summon = card->value("name", name), source = "Granted: " + summon + " Origin";
            loadOrigin(b, *card, level, source);
            copies.push_back({.kind = "origin", .family = summon, .name = summon, .source = source, .effectStat = "OriginEffect"});
        }
        else b.lines.push_back({"Granted", name, false, false, "unknown Spirit Magus"});
    }
    std::set<std::string> grantedLoaded;
    for (const auto& [name, level, conditions] : granted) {
        const std::string card = cardName(name), key = card + "#" + conditionKey(conditions);
        if (level < bestByCondition[key] || !grantedLoaded.insert(key).second) {
            b.lines.push_back({"Granted: " + name, name, true, true, "inactive: the same aura counts once"});
            continue;
        }
        // Each condition's copy has a source of its own until the strongest is picked (strongestCopies).
        const std::string source = "Granted: " + name + "\x01" + std::to_string(grantedLoaded.size());
        const std::size_t first = b.mods.mods().size();
        const bool aura = loadAura(b, data, name, level, source);
        for (std::size_t i = first; i < b.mods.mods().size(); ++i)
            b.mods.mutableMods()[i].conditions.insert(b.mods.mutableMods()[i].conditions.end(), conditions.begin(), conditions.end());
        if (aura && countedAuras.insert(card).second) ++auras;
        copies.push_back({.kind = "aura", .family = card, .name = name, .source = source, .conditions = conditions,
                          .lost = "inactive: the same aura counts once"});
    }
    // Multi-Coupling Equation (owner, 2026-11-07): Empower and Defensive skills affecting you, those in the skill slots
    // and those items and other sources grant. Config "empower or defensive skills affecting you" sets the count.
    if (!b.config.var("empower or defensive skills affecting you")) {
        auto empowerOrDefensive = [&](const std::string& name) {
            const nlohmann::json* card = data.skill(name);
            if (!card) return false;
            const nlohmann::json& tagNames = arr(*card, "tags");
            return std::ranges::find(tagNames, nlohmann::json("Empower")) != tagNames.end() ||
                   std::ranges::find(tagNames, nlohmann::json("Defensive")) != tagNames.end();
        };
        std::set<std::string> affecting;
        for (const auto& s : arr(skills, "active"))
            if (s.is_object() && s.value("enabled", true) && empowerOrDefensive(s.value("name", "")))
                affecting.insert(std::string(baseSkillName(s.value("name", ""))));
        for (const auto& [name, level, conditions] : granted)
            if (empowerOrDefensive(name)) affecting.insert(name);
        b.config.vars["empower or defensive skills affecting you"] = static_cast<double>(affecting.size());
    }
}

// "When affected by 5 or more Auras" counts all Auras (owner, 2026-11-05): those of the passive slots and items here,
// Precise: Rejuvenation once the Config's flags are in (below). No follower's skill pool has an Aura; one a follower's
// line grants counts as an item's. Config "auras" sets the count.
void LoadContext::auraCount() {
    aurasSet = b.config.var("auras").has_value();
    if (!aurasSet) b.config.vars["auras"] = auras;
}

// Pungent Stimulant Salt: "Every 6 s, randomly prepares an installed Empower or Curse Skill" (owner's Sage, 2026-10-29). With
// the slot's Hand Cast box off it alone casts the skill (2026-12-31): the seconds between two casts, 0 when it does not.
// ASSUMED: with more than one such skill installed each gets an even share of the picks, evenly spaced.
double LoadContext::preparedEvery(TagMask tags, const nlohmann::json& slot) const {
    const TagMask prepared = bit(SkillTag::Empower) | bit(SkillTag::Curse);
    if (!(tags & prepared) || slot.value("hand_cast", true)) return 0.0;
    const nlohmann::json& supports = arr(slot, "supports");
    if (!mediumOf(supports).empty() || std::ranges::any_of(supports, [](const nlohmann::json& s) { return s.is_object() && s.value("name", "") == "Preparation"; }))
        return 0.0;
    double every = 0.0;
    for (const Mod& m : b.mods.mods())
        if (m.stat == "PreparesSkill" && m.value > 0.0) every = every > 0.0 ? std::min(every, m.value) : m.value;
    std::set<std::string> installed;
    for (const auto& s : arr(skills, "active")) {
        const nlohmann::json* card = s.is_object() ? data.skill(s.value("name", "")) : nullptr;
        if (card && s.value("name", "") != realMain && (cardTags(*card) & prepared)) installed.insert(s.value("name", ""));
    }
    return every * static_cast<double>(std::max<std::size_t>(1, installed.size()));
}

// A slotted Empower Skill or Warcry is cast by hand unless an Activation Medium (any trigger) or Preparation supports it
// (owner, 2026-11-10); a hand cast takes its card's Cast Speed unless the skill has no cast animation (Dark Gate, Bull's Rage;
// cast_animation_owner.json).
void LoadContext::handCastOf(EmpowerBuff& buff, const nlohmann::json& card, const nlohmann::json& supports) {
    buff.medium = mediumOf(supports);
    buff.handCast = buff.medium.empty() && std::ranges::none_of(supports, [](const nlohmann::json& s) {
        return s.is_object() && s.value("name", "") == "Preparation";
    });
    const nlohmann::json& stats = obj(card, "stats");
    if (card.value("cast_animation", true) && stats.contains("Cast Speed") && stats["Cast Speed"].is_string())
        buff.cardCastSpeed = std::atof(stats["Cast Speed"].get<std::string>().c_str());
}

TagMask slotTags(const GameData& data, const nlohmann::json& card, const nlohmann::json& supports) {
    return withSupportTags(data, cardTags(card), supports);
}

// What "all Lv. 20 Empower Skills" and "a Lv. 20 Empower Skill or Defensive Skill" draw from: skills a player can have, as the
// app's skill picker lists them (owner, 2026-12-31). Not the followers' Tartarus skills, a minion's (Blazing Spin), one an item
// grants, one no hero slots, or (ASSUMED) one a hero trait puts in a slot itself.
bool playersOwn(const std::string& name, const nlohmann::json& card) {
    static const std::set<std::string> kPlacedByTrait = {"Vendetta", "Endless Vendetta", "Stasis Vault", "Supreme Descent", "Selves of All Realms"};
    return name.find("Tartarus: ") == std::string::npos && !(cardTags(card) & bit(SkillTag::Support)) && !card.value("minion_skill", false) &&
           !card.value("not_slotted", false) && !card.contains("granted_by") && !kPlacedByTrait.contains(name);
}

// Miraculous Gain's first pick (owner, 2026-12-04): "Triggers a Lv. 20 Empower Skill or Defensive Skill that might be
// useful" is any Empower or Defensive skill a player can have, at random. Each one's buff lines are timed effects: up for its
// duration (x Skill Effect Duration) once every 1 / (Gains a second x 1/4 x 1/N) s, at most all the time; the calc sets
// the interval from the Gains a second (CalcContext::miraculousSkills). ASSUMED: each buff lasts its own duration, and
// Empower Effect scales an Empower's lines as for a slotted one.
void LoadContext::miraculousGainSkills() {
    if (!b.mods.flag("MiraculousGain", EvalContext{0, 0, &b.config, "", nullptr}) || !data.skills.is_object()) return;
    auto defensive = [](const nlohmann::json& card) {
        const nlohmann::json& tags = arr(card, "tags");
        return std::ranges::find(tags, nlohmann::json("Defensive")) != tags.end();
    };
    std::vector<std::pair<std::string, const nlohmann::json*>> pool;
    for (const auto& [name, card] : data.skills.items()) {
        const TagMask tags = cardTags(card);
        if ((tags & bit(SkillTag::Empower)) == 0 && !defensive(card)) continue;
        if (!playersOwn(name, card)) continue;
        pool.emplace_back(name, &card);
    }
    if (pool.empty()) return;
    const double pick = 0.25 / static_cast<double>(pool.size());
    // One of the skill's buffs at a time (owner, 2026-12-30): these count while yours is down. ASSUMED: yours is the stronger.
    auto whileYoursIsDown = [&](const std::string& name) {
        const auto up = buffsUp.find(name);
        return up == buffsUp.end() ? 1.0 : 1.0 - up->second;
    };
    for (const auto& [name, card] : pool) {
        const TagMask tags = cardTags(*card);
        const EmpowerBuff buff = readEmpower(*card, 20, name, tags);
        if (buff.lines.empty() || buff.duration <= 0.0) continue;
        const bool empower = (tags & bit(SkillTag::Empower)) != 0;
        const std::size_t from = b.mods.mods().size(), linesFrom = b.lines.size();
        addLines(b, buff.lines, "Miraculous Gain: " + name, {.multiplier = whileYoursIsDown(name), .effectStat = empower ? "EmpowerEffect" : "", .effectScope = empower ? name : ""});
        // Only lines that add up can be averaged over time: Increased and additional bonuses, flat ratings and added damage.
        // Flags and set values (a fixed Projectile Quantity, a set cooldown) would hold all the time, so they are left out.
        static const std::set<std::string> kAddingBase = {"CritRating", "AddedDamageMin", "AddedDamageMax", "Penetration",
                                                          "CritDamage", "Armor", "Evasion", "MaxLife", "MaxEnergyShield"};
        auto& mods = b.mods.mutableMods();
        for (std::size_t i = mods.size(); i-- > from;) {
            Mod& m = mods[i];
            const bool adds = m.type == ModType::Increased || m.type == ModType::Additional ||
                              (m.type == ModType::Base && kAddingBase.contains(m.stat));
            if (!adds) {
                mods.erase(mods.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            m.timedSeconds = buff.duration;
            m.timedCooldown = 1.0 / pick;   // at one Gain a second
        }
        // The pool's cards are not the build's lines: what the parser cannot read there is not listed as left out.
        std::erase_if(b.lines, [&, i = std::size_t{0}](const auto& l) mutable { return i++ >= linesFrom && !l.ok; });
    }
}

// Resurrection Warcry's heal at each cast. "Not affected by Warcry effects" (tlidb); Restoration Effect and Duration are.
Mod LoadContext::warcryHeal(const EmpowerBuff& buff, double cycle, const EvalContext& ctx) const {
    RestorationHeal heal{buff.name, buff.restoresLife, true, buff.restoresWithin, cycle, 1.0, buff.restoresOn};
    heal.cooldown = std::max(cycle, b.mods.sum(ModType::Base, {"PrepareInterval"}, ctx));
    const double more = b.mods.more({"RestorationEffect"}, ctx), increased = 1.0 + b.mods.sum(ModType::Increased, {"RestorationEffect"}, ctx) / 100.0;
    heal.amount *= increased * more;
    heal.atLowLife = increased > 0.0 ? 1.0 + b.mods.sum(ModType::Increased, {"RestorationEffectAtLow"}, ctx) / 100.0 / increased : 1.0;
    heal.seconds = b.mods.flag("RestorationInstant", ctx) ? 0.0 : heal.seconds * std::max(0.0, 1.0 + b.mods.sum(ModType::Increased, {"RestorationDuration"}, ctx) / 100.0);
    heal.sticky = b.mods.flag("RestorationSticky", ctx);
    heal.moreTaken = b.mods.sum(ModType::Base, {"RestorationMoreTaken"}, ctx);
    return heal.mod();
}

// Lines under a condition that holds for a share of the time: they count at that share, unless the Config sets the condition itself.
void LoadContext::countAtShare(const std::string& flag, double share) {
    if (share <= 0.0 || b.config.flags.contains(flag)) return;
    bool any = false;
    for (Mod& m : b.mods.mutableMods()) {
        if (std::ranges::none_of(m.conditions, [&](const Condition& c) { return c.flag == flag && !c.negate; })) continue;
        m.value *= share;
        any = true;
    }
    if (any) b.config.flags[flag] = true;
}

// How long an Empower, Warcry or Defensive buff lasts, how often it comes back and the share of the time it is up, with `mods`
// (the build's, or those without the slotted copy's supports: strongestBuffs).
LoadContext::BuffTimes LoadContext::buffTimes(const EmpowerBuff& buff, const ModDB& mods) const {
    const EvalContext ctx{buff.tags, 0, &b.config, buff.name, nullptr};
    double duration = (buff.duration + buff.durationAtMax) *
                      (1.0 + (mods.sum(ModType::Increased, {"SkillEffectDuration"}, ctx) +
                              (buff.warcry ? 0.0 : mods.sum(ModType::Increased, {"EmpowerDefensiveDuration"}, ctx))) / 100.0) *
                      mods.more({"SkillEffectDuration"}, ctx);
    // "+1% additional duration for the current Warcry for each enemy affected by Warcry" (owner, 2026-11-01): the
    // enemies it affects as SkillDps counts them (an Elite dummy is 5, plus the minimum), or the Config's.
    if (buff.warcry)
        if (const double perEnemy = mods.sum(ModType::Base, {"WarcryDurationPerEnemy"}, ctx); perEnemy != 0.0) {
            const double enemies = b.config.var("enemies affected by warcry")
                                       .value_or(b.config.var("enemy count")
                                                     .value_or(b.config.flag("not fighting an elite") ? 1.0 : constants::kEliteEnemyCount) +
                                                 mods.sum(ModType::Base, {"WarcryMinEnemies"}, ctx));
            duration *= std::max(0.0, 1.0 + perEnemy / 100.0 * enemies);
        }
    // A Warcry also takes Warcry Cooldown Recovery Speed (ASSUMED: in the same sum).
    const double recovery =
        (1.0 + mods.sum(ModType::Increased, {"CooldownRecoverySpeed"}, ctx) / 100.0 +
         (buff.warcry ? mods.sum(ModType::Increased, {"WarcryCooldownRecoverySpeed"}, ctx) / 100.0 : 0.0)) *
        mods.more({"CooldownRecoverySpeed"}, ctx);
    if (buff.fixedTimes) duration = buff.duration;
    double uptime = 1.0;
    const double cycle = std::max(
        recovery > 0.0 ? limitCooldown(buff.cooldown / recovery, buff.cooldownFloor, buff.cooldownCeiling) : 0.0, buff.minInterval);
    if (duration > 0.0 && cycle > 0.0) uptime = std::clamp(duration / cycle, 0.0, 1.0);
    // Track with the dummy not Locked On (owner, 2026-12-07): never cast.
    if (buff.medium == "Activation Medium: Track" && !b.config.flag("enemy locked on")) uptime = 0.0;
    // Config names the skill, whichever copy of it counts ("Ice Bond (2)").
    uptime = b.config.varOr(normalizeText(std::string(baseSkillName(buff.name))) + " uptime", uptime);
    uptime = std::clamp(b.config.varOr(normalizeText(buff.name) + " uptime", uptime), 0.0, 1.0);
    // A trait that prepares the installed Empower Skills (Pungent Stimulant Salt; owner, 2026-11-10: Mia's Secret Origin
    // Unleash is cast by it) casts them, not you.
    // Burst of Anger (owner, 2026-12-06): "+10% chance to refresh the skill's Duration upon hitting an Elite" keeps it
    // up the whole fight against an Elite (the dummy), unless Config says the fight is not one.
    if (!b.config.flag("not fighting an elite") && !b.config.var(normalizeText(buff.name) + " uptime") &&
        std::ranges::any_of(buff.lines, [](const nlohmann::json& l) {
            return l.is_string() && normalizeText(l.get<std::string>()).find("refresh the skill's duration upon hitting an elite") != std::string::npos;
        }))
        uptime = 1.0;
    return {duration, cycle, uptime};
}

// A Defensive skill's lines at `share` of their value. Defensive Skill Effect scales its own lines (owner's sheet, 2026-12-31:
// Brisk Wind's Evasion with Storm's Command). ASSUMED: that goes for every number of them (not
// the share of each hit Stoneskin takes) and none of its supports'.
void LoadContext::defensiveLines(BuildState& to, const EmpowerBuff& buff, double share) {
    nlohmann::json own = nlohmann::json::array(), supports = nlohmann::json::array();
    for (std::size_t i = 0; i < buff.lines.size(); ++i) (i < buff.ownLines ? own : supports).push_back(buff.lines[i]);
    addLines(to, own, "Defensive: " + buff.name, {.multiplier = share, .effectStat = "DefensiveEffect", .effectScope = buff.name});
    addLines(to, supports, "Defensive: " + buff.name, {.multiplier = share});
}

// Empower buffs are up for duration / (cooldown / recovery) of the time, with the character's own Cooldown
// Recovery Speed and Skill Effect Duration (owner), as the Follower tab works out follower skills. Each line
// counts at that share of its value (the time-averaged effect). Config var "<skill> uptime" overrides it.
void LoadContext::empowerUptime() {
    double warcriesRecently = 0.0, empowerOrDefensiveRecently = 0.0;
    double noDefensive = 1.0;   // without a Defensive Skill Effect. ASSUMED: each up on its own share, whatever the others do
    double defensiveCycle = 0.0;
    double noWarcry = 1.0;   // the share of the time without a Warcry in the last 8 s
    std::map<std::string, double> empowersUp;   // each Empower Skill's share of the time (Empowered Insight)
    double empowerCycle = 0.0, empowerOrDefensiveCycle = 0.0;   // the shortest (anyCastEffects)
    auto shortest = [](double& least, double cycle) { least = least > 0.0 ? std::min(least, cycle) : cycle; };
    // "Unable to use Empower Skills" / "Unable to trigger Empower Skills" (Tyrant's Smoldering Hold): no Empower buffs
    // (owner, 2026-11-03: a restriction removes what it names). Warcries are not Empower skills.
    const bool noEmpower = b.mods.flag("NoEmpowerSkills", EvalContext{0, 0, &b.config, "", nullptr});
    for (const EmpowerBuff& buff : empowerBuffs) {
        const EvalContext ctx{buff.tags, 0, &b.config, buff.name, nullptr};
        if (noEmpower && !buff.warcry && !buff.defensive) {
            b.lines.push_back({"Empower: " + buff.name, buff.name, true, true, "inactive: unable to use Empower Skills"});
            continue;
        }
        if (buff.defensive && switchedOff(buff.condition)) {
            b.lines.push_back({"Defensive: " + buff.name, buff.name, true, true, "inactive: needs " + buff.condition});
            continue;
        }
        if (buff.effectPerStack > 0.0) {
            const double stacks = 5.0 + b.mods.sum(ModType::Base, {"MaxChanneledStacks"}, ctx);
            addLines(b, nlohmann::json::array({std::format("+{:g}% additional Empower Effect", buff.effectPerStack * stacks)}),
                     "Empower: " + buff.name, {.scope = buff.name});
        }
        const auto [duration, cycle, uptime] = buffTimes(buff, b.mods);
        double& up = buffsUp[std::string(baseSkillName(buff.name))];
        up = std::max(up, uptime);
        // A Defensive skill's lines: averaged over its cycle, also in the Dummy (they change no damage, so timing them
        // would only slow it down); no cast time and no Empower Effect.
        if (buff.defensive) {
            defensiveLines(b, buff, uptime);
            for (Mod& m : b.mods.mutableMods())   // Obscure: its Blur Rating at each cast, as Rating a second
                if (m.stat == "BlurRatingOnCast" && m.source == "Defensive: " + buff.name) {
                    m.stat = "BlurRatingPerSecond";
                    m.value = uptime > 0.0 && cycle > 0.0 ? m.value / uptime / cycle : 0.0;
                }
            ownCastEffects(buff, uptime, cycle);
            if (uptime > 0.0) barrierOnDefensive(buff.name, cycle);
            noDefensive *= 1.0 - uptime;
            if (uptime > 0.0 && cycle > 0.0) shortest(defensiveCycle, cycle);
            if (uptime > 0.0 && cycle > 0.0) {
                shortest(empowerOrDefensiveCycle, cycle);
                empowerOrDefensiveRecently += constants::kRecentlySeconds / cycle;
            }
            continue;
        }
        ownCastEffects(buff, uptime, cycle);
        if (!buff.warcry && uptime > 0.0 && cycle > 0.0) {
            shortest(empowerCycle, cycle);
            empowerOrDefensiveRecently += constants::kRecentlySeconds / cycle;
            shortest(empowerOrDefensiveCycle, cycle);
        }
        if (buff.costsLife > 0.0 && uptime > 0.0 && cycle > 0.0) {   // at each cast. ASSUMED: of Max Life, as it would be of Max Mana
            Mod cost{};
            cost.stat = "PoolLoss";
            cost.type = ModType::Base;
            cost.value = buff.costsLife;
            cost.group = std::format("life|max|Time|{}", cycle);
            cost.source = buff.name;
            b.mods.add(std::move(cost));
        }
        if (buff.restoresLife > 0.0 && uptime > 0.0 && !b.mods.flag("NoRestorationSkills", ctx)) b.mods.add(warcryHeal(buff, cycle, ctx));
        const bool handCast = buff.handCast && (buff.warcry || std::ranges::none_of(b.mods.mods(), [](const Mod& m) {
                                                    return m.stat == "PreparesSkill" && m.value > 0.0;
                                                }));
        // Its cast animation (owner, 2026-11-10): the card's Cast Speed with your Cast Speed (ASSUMED: as a spell's).
        double castSeconds = 0.0;
        // "Warcry is cast immediately" (Belt, Captain Kitty; owner, 2026-12-04): no cast animation for a Warcry.
        const bool instant = buff.warcry && b.mods.flag("WarcryInstant", ctx);
        if (handCast && !instant && buff.cardCastSpeed > 0.0) {
            const double speed = buff.cardCastSpeed * (1.0 + b.mods.sum(ModType::Increased, {"CastSpeed"}, ctx) / 100.0) * b.mods.more({"CastSpeed"}, ctx);
            if (speed > 0.0) castSeconds = 1.0 / speed;
        }
        b.buffUptimes.push_back({buff.name, uptime, duration, cycle, handCast, castSeconds, buff.medium});
        b.buffUptimes.back().untilNoMana = duration <= 0.0 && std::ranges::any_of(buff.lines, [](const nlohmann::json& l) {
            return l.is_string() && normalizeText(l.get<std::string>()).find("when mana drops to 0") != std::string::npos;
        });
        // ASSUMED: Empower Effect scales the Command gained, as it does the Euphoria's other lines.
        if (!buff.warcry && cycle > 0.0) {
            static const Re kGainsCommand(R"(^gains ([\d.]+) command$)");
            const double effect = (1.0 + b.mods.sum(ModType::Increased, {"EmpowerEffect"}, ctx) / 100.0) * b.mods.more({"EmpowerEffect"}, ctx);
            for (const auto& l : buff.lines) {
                const std::string text = l.is_string() ? normalizeText(l.get<std::string>()) : "";
                if (std::smatch cm; rxMatch(text, cm, kGainsCommand)) commandBursts.push_back({std::stod(cm[1].str()) * effect, cycle, buff.name});
            }
        }
        // A Summon skill cast on its cooldown (Dark Gate, Machine Army) gives Moto's Order Calling Overload (owner,
        // 2026-11-04: any minion skill's cast, SkillDps).
        if (!buff.warcry && cycle > 0.0 && (buff.tags & bit(SkillTag::Summon))) {
            b.summonCycles.push_back(cycle);
            b.summonSkills.push_back(buff.name);
        }
        // "For each time Warcry has been cast recently" (owner, 2026-11-01): each Warcry's casts of the last 4 s.
        if (buff.warcry && cycle > 0.0) warcriesRecently += constants::kRecentlySeconds / cycle;
        constexpr double kWarcryWindow = 8.0;   // "if you have used a Warcry Skill in the last 8s"
        if (buff.warcry && uptime > 0.0) noWarcry *= 1.0 - (cycle > 0.0 ? std::min(1.0, kWarcryWindow / cycle) : 1.0);
        // Lion's Roars (owner, 2026-12-07): a stack for each cast of the last 5 s (its casts a second x 5 s, up to 5), each
        // "+4% Warcry Effect". ASSUMED: the 5 s is not lengthened by Skill Effect Duration. Config var "lion's roars stacks".
        if (const double per = b.mods.sum(ModType::Base, {"WarcryEffectPerCastBuff"}, ctx); buff.warcry && per != 0.0 && cycle > 0.0) {
            const double most = b.mods.sum(ModType::Base, {"CastBuffMaxStacks"}, ctx);
            double stacks = b.mods.sum(ModType::Base, {"CastBuffSeconds"}, ctx) / cycle;
            if (most > 0.0) stacks = std::min(stacks, most);
            stacks = b.config.varOr("lion's roars stacks", stacks);
            addLines(b, nlohmann::json::array({std::format("+{:g}% Warcry Effect", per * stacks)}), "Warcry: " + buff.name,
                     {.scope = buff.name});
        }
        const std::size_t before = b.mods.mods().size();
        if (buff.warcry)
            addLines(b, buff.lines, "Warcry: " + buff.name,
                     {.multiplier = uptime, .effectStat = "WarcryEffect", .effectScope = buff.name, .condition = buff.condition});
        else
            addLines(b, buff.lines, "Empower: " + buff.name,
                     {.multiplier = uptime, .effectStat = "EmpowerEffect", .effectScope = buff.name, .condition = buff.condition});
        ailmentsTakeTheirOwnLine(b, before);
        if (buff.allies) alliesToo(b, before);
        // Empowered Element's "while the supported skill lasts" (supportLines above): its share of the time.
        if (!buff.warcry) countAtShare(normalizeText(std::string(baseSkillName(buff.name))) + " is active", uptime);
        if (!buff.warcry && uptime > 0.0) empowersUp[std::string(baseSkillName(buff.name))] = uptime;
        // Black Hole's own Affliction, for every Damage Over Time of yours.
        if (buff.afflictionPerSecond > 0.0)
            addLines(b, nlohmann::json::array({std::format("{:g} Affliction inflicted per second", buff.afflictionPerSecond)}),
                     "Empower: " + buff.name, {.multiplier = uptime, .condition = buff.condition});
    }

    // Empowered Insight: "while affected by at least 2 Empower Skill(s)": the share of the time two or more are up. ASSUMED: each
    // up on its own share, whatever the others do.
    double none = 1.0, one = 0.0;
    for (const auto& [name, up] : empowersUp) {
        one = one * (1.0 - up) + none * up;
        none *= 1.0 - up;
    }
    countAtShare("affected by at least 2 empower skill", std::max(0.0, 1.0 - none - one));

    anyCastEffects(empowerCycle, empowerOrDefensiveCycle);
    b.config.vars.try_emplace("warcries cast recently", warcriesRecently);
    // The Nether King's "for each Empower or Defensive Skill cast recently": the casts of the last 4 s, each on its own cycle.
    b.config.vars.try_emplace("empower or defensive skills cast recently", empowerOrDefensiveRecently);
    countAtShare("used a warcry skill in the last 8s", 1.0 - noWarcry);
    countAtShare("a defensive skill effect is active", 1.0 - noDefensive);
    // "if you have cast an Elixir Skill, an Empower Skill, and a Defensive Skill recently". ASSUMED: held as long as the rarer of the last
    // two is recent, with any Elixir in the build.
    if (const double slower = std::max(empowerCycle, defensiveCycle); empowerCycle > 0.0 && defensiveCycle > 0.0 && !b.elixirs.empty())
        countAtShare("cast an elixir skill, an empower skill, and a defensive skill recently", std::min(1.0, constants::kRecentlySeconds / slower));

    // The main skill's Mana Cost, for "consumed ... of Max Life recently" (Awakening Skull).
    for (const auto& s : arr(skills, "active")) {
        const nlohmann::json* card = s.is_object() ? data.skill(s.value("name", "")) : nullptr;
        if (!card || s.value("name", "") != b.main.name) continue;
        const nlohmann::json& stats = obj(*card, "stats");
        double cost = stats.contains("Mana Cost") ? std::atof(stats["Mana Cost"].get<std::string>().c_str()) : 0.0;
        for (const auto& sup : arr(s, "supports"))
            if (sup.is_object() && !sup.value("name", "").empty())
                cost *= percentStat(data.skill(sup.value("name", "")), "Mana Cost Multiplier", 100.0) / 100.0;
        b.main.manaCost = cost;
    }

    // Selena (owner, 2026-10-28). Silencing Severance: the Main Terra Skill is supported by Activation Medium: Terra
    // (+30% additional damage, seals 20% Mana, or Life with Drenched Hem). The Terra follows you, so the dummy is always
    // in it: Crimson Tide is up and The Paradise I Curse's Ominous curses it.
    if (b.main.tags & bit(SkillTag::Terra)) {
        const EvalContext mainCtx{b.main.tags, 0, &b.config, b.main.name, nullptr};
        if (b.mods.flag("TerraMedium", mainCtx)) {
            addLine(b, "+30% additional damage for the supported skill", "Activation Medium: Terra", {.scope = b.main.name});
            b.sealedSkills.push_back({"Activation Medium: Terra", b.main.tags, 20.0, {}});
        }
        if (b.mods.flag("CrimsonTide", mainCtx)) b.config.flags["crimson tide"] = true;
        if (b.mods.flag("TerraCurse", mainCtx)) b.config.flags["cursed"] = true;
    }
}

// Focus strikes (owner, 2026-11-03: "part of the focus skill's damage"): each worked out like a Full DPS skill, the
// Focus skill in the main skill's place with its own level and supports, cast only by its Focus Pts (SkillDps).
// Flame Focus: Flint (tlidb hover): "other skills consume 100 Focus Pts on hit and trigger the supported skill",
// which casts Melting Strike: "Rains down 1 meteor on enemies, dealing 20 - 20 Spell Fire Damage ..., then dealing
// 498 Fire Damage Over Time per second to them for 1s. The skill's Base Critical Strike Rating is 0." ASSUMED: those
// are its Lv. 20 values, scaled by level as a card's are, and a new strike refreshes the 1 s of damage over time.
void LoadContext::focusStrikeSkills() {
    if (b.mods.flag("MeltingStrike", EvalContext{b.main.tags, 0, &b.config, b.main.name, nullptr})) {
        b.main.spellParts = {{"melting strike", 20.0, 20.0}};
        b.main.baseMin = b.main.baseMax = 20.0;
        b.main.damageType = DamageType::Fire;
        b.main.dotPerSecond = 498.0;
        b.main.dotDuration = 1.0;
    }
    // Ice Focus: Solemn Chill: the storm deals its Cold Damage a second in place of the Glacial Spikes, for as long as there are
    // Pts to spend (each second's 80 Pts are one strike here).
    auto solemnChill = [&](const std::string& skill) -> const Mod* {
        for (const Mod& m : b.mods.mods())
            if (m.stat == "SolemnChill" && m.skillScope == skill) return &m;
        return nullptr;
    };
    if (const Mod* chill = solemnChill(b.main.name)) {
        b.main.spellParts.clear();
        b.main.baseMin = b.main.baseMax = 0.0;
        b.main.damageType = DamageType::Cold;
        b.main.dotPerSecond = chill->value;
        b.main.dotDuration = 1.0;
    }
    // Another skill's hits feed the Focus skills the main skill cannot (FullDps.cpp focusFeeder): "focus_from" names it,
    // "focus_names" what it feeds.
    const bool feeds = skills.contains("focus_from") && skills.value("focus_from", "") == b.main.name &&
                       !skills.value("debuffs_only", false) && !skills.value("uses_only", false);
    const nlohmann::json& fed = arr(skills, "focus_names");
    if (feeds || !skills.contains("real_main"))
        for (FocusPassive& fp : focusPassives) {
            if (feeds && std::ranges::find(fed, nlohmann::json(fp.strike.name)) == fed.end()) continue;
            if (const Mod* chill = solemnChill(fp.strike.name)) {
                fp.strike.cost = std::stod(chill->group);
                fp.strike.minInterval = 1.0;
            }
            if (fp.strike.trigger == "defeat" &&
                std::ranges::any_of(b.mods.mods(), [&](const Mod& m) { return m.stat == "FocusOnHit" && m.skillScope == fp.strike.name; })) {
                fp.strike.trigger = "hit";
                fp.strike.cost = 100.0;
            }
            nlohmann::json strike = build;
            strike["skills"] = skills;
            strike["skills"]["main"] = fp.strike.name;
            strike["skills"]["real_main"] = realMain;
            if (!strike["skills"]["active"].is_array()) strike["skills"]["active"] = nlohmann::json::array();
            strike["skills"]["active"].push_back({{"name", fp.strike.name}, {"level", fp.level}, {"fixed_level", true},
                                                  {"passive", true}, {"supports", arr(fp.slot, "supports")}});
            strike["config"]["vars"]["triggered casts per second"] = 0.0;   // set by SkillDps
            auto state = std::make_shared<BuildState>(loadBuild(data, strike));
            state->main.autoCast = true;
            state->config.flags["skill triggered"] = true;
            BuildState::FocusStrike f = fp.strike;
            f.state = std::move(state);
            b.focusStrikes.push_back(std::move(f));
        }
}

// Other skills' own Numbing (owner, 2026-11-11): each skill ticked for Full DPS (and the build's main skill, in another
// skill's pass) gets its own calculation, and publishes the Numbed stacks its own lines keep up with their strength.
// Only skills with lines of their own that Numb or raise Numbed Effect are worked out. Not in those passes themselves.
// With a "per stack of Wilt inflicted" line, every one of them is, for the Wilt its hits inflict.
void LoadContext::fullDpsNumbed() {
    if (skills.value("debuffs_only", false) || skills.value("uses_only", false)) return;
    // Thunder Focus: Tremor's, which the skill feeding it found (FullDps.cpp focusNumbed); that skill works them out itself.
    for (const auto& n : arr(skills, "focus_numbed"))
        if (n.value("from", "") != b.main.name && n.value("skill", "") != b.main.name)
            b.fullDpsNumbed.push_back({n.value("skill", ""), n.value("stacks", 0.0), n.value("per_stack", 0.0), n.value("hit_stacks", 0.0),
                                       n.value("lightning_only", true), n.value("inflicts", 0.0), {}});
    const std::string buildMain = realMain.empty() ? b.main.name : realMain;
    std::vector<std::string> others;
    const nlohmann::json* mainCard = data.skill(buildMain);
    const bool focusMain = mainCard && (cardTags(*mainCard) & bit(SkillTag::Focus));   // its strikes' Numbed comes from what feeds it
    if (buildMain != b.main.name && !focusMain) others.push_back(buildMain);
    for (const auto& slot : arr(skills, "active")) {
        if (!slot.is_object() || !slot.value("full_dps", false)) continue;
        const std::string name = slot.value("name", "");
        if (!name.empty() && name != b.main.name && std::ranges::find(others, name) == others.end()) others.push_back(name);
    }
    static const std::set<std::string> kOwnNumbing = {"NumbedOwnStacks", "ShadowNumbChance", "NumbedPerInterval", "NumbedPerFocus"};
    NumbedPasses* passes = tNumbedPasses;   // what the build's other parts found: the same for this one
    const bool countsWilt = std::ranges::any_of(b.mods.mods(), [](const Mod& m) {
        return (m.per && m.per->var == "wilt inflicted recently") ||
               std::ranges::any_of(m.conditions, [](const Condition& c) { return c.var == "wilt inflicted recently"; });
    });
    const std::string slots = "|" + std::to_string(arr(skills, "active").size()) + (countsWilt ? "|wilt" : "");
    for (const std::string& name : others) {
        if (passes) {
            const std::lock_guard lock(passes->mutex);
            if (const auto it = passes->known.find(name + slots); it != passes->known.end()) {
                if (it->second.found) b.fullDpsNumbed.push_back(*it->second.found);
                b.otherWiltPerSecond += it->second.wiltPerSecond;
                ConfigReadLog::add(it->second.reads);
                continue;
            }
        }
        NumbedPasses::Pass pass;
        std::optional<BuildState::PublishedNumbed>& found = pass.found;
        std::optional<ConfigReadLog> log;   // its reads apart, added to this part's log below
        if (passes && ConfigReadLog::isOpen()) log.emplace(pass.reads);
        nlohmann::json other = build;
        other["skills"] = skills;
        other["skills"]["main"] = name;
        other["skills"]["real_main"] = buildMain;
        other["skills"]["debuffs_only"] = true;
        const BuildState state = loadBuild(data, other);
        const bool numbs = std::ranges::any_of(state.mods.mods(), [&](const Mod& m) { return m.skillScope == name && kOwnNumbing.contains(m.stat); });
        if (numbs || countsWilt) {
            const SkillDpsResult r = calculateMainSkillDps(state);
            pass.wiltPerSecond = r.castsPerSecond * r.hitsPerCast * r.wiltPerHit;
            if (numbs && r.ownNumbStacks > 0.0)
                found = {name, r.ownNumbStacks, r.ownNumbPerStack, r.ownNumbHitStacks, r.ownNumbLightningOnly, r.ownNumbInflictsPerSecond, r.ownNumbCycle};
        }
        if (found) b.fullDpsNumbed.push_back(*found);
        b.otherWiltPerSecond += pass.wiltPerSecond;
        if (!passes) continue;
        log.reset();
        ConfigReadLog::add(pass.reads);
        const std::lock_guard lock(passes->mutex);
        passes->known.emplace(name + slots, std::move(pass));
    }
}

// "+20% Minion Spell Burst Charge Speed for each time Channeled Skill is used recently": each round of the channel, where it gains a stack,
// is a use (owner, 2026-12-29). ASSUMED: with several Channeled Skills in active slots you channel the fastest, without a break; one on an
// Activation Medium is left out. Config "channeled skill uses recently" sets the count.
void LoadContext::channeledSkillUses() {
    constexpr const char* kUses = "channeled skill uses recently";
    if (skills.value("debuffs_only", false) || skills.value("uses_only", false) || b.config.var(kUses) ||
        std::ranges::none_of(b.mods.mods(), [&](const Mod& m) { return m.per && m.per->var == kUses; }))
        return;
    double fastest = 0.0;
    for (const auto& slot : arr(skills, "active")) {
        const nlohmann::json* card = slot.is_object() && slot.value("enabled", true) ? data.skill(slot.value("name", "")) : nullptr;
        if (!card || !(slotTags(data, *card, arr(slot, "supports")) & bit(SkillTag::Channeled)) || !mediumOf(arr(slot, "supports")).empty()) continue;
        nlohmann::json other = build;
        other["skills"] = skills;
        other["skills"]["main"] = slot.value("name", "");
        other["skills"]["real_main"] = realMain.empty() ? b.main.name : realMain;
        other["skills"]["uses_only"] = true;
        fastest = std::max(fastest, calculateMainSkillDps(loadBuild(data, other)).castsPerSecond);
    }
    b.config.vars[kUses] = fastest * constants::kRecentlySeconds;
}

// BuildState::otherUsedTags: Fortitude is gained by any skill in use with the tag its line names (owner, 2026-12-25).
void LoadContext::otherUsedTags() {
    for (const auto& slot : arr(skills, "active")) {
        if (!slot.is_object() || !slot.value("enabled", true)) continue;
        const std::string name = slot.value("name", "");
        if (name.empty() || name == b.main.name || !(slot.value("full_dps", false) || name == realMain) || !slotUsed(slot)) continue;
        if (const nlohmann::json* card = data.skill(name); card && !(cardTags(*card) & bit(SkillTag::Summon)))
            b.otherUsedTags |= cardTags(*card);
    }
}

// What other slotted skills bring that takes a calculation of their own (owner, 2026-12-23): your hits a second for Machine's Joy
// (the skills ticked for Full DPS that are not minions'), and Bleak Grass' "enemies take +4% additional Erosion Damage" from a
// slotted Summon Erosion Magus, for whatever skill is worked out. Not in those passes themselves.
void LoadContext::otherSkillsHits() {
    if (skills.value("debuffs_only", false) || skills.value("uses_only", false)) return;
    const std::string buildMain = realMain.empty() ? b.main.name : realMain;
    auto workOut = [&](const std::string& name) {
        nlohmann::json other = build;
        other["skills"] = skills;
        other["skills"]["main"] = name;
        other["skills"]["real_main"] = buildMain;
        other["skills"]["debuffs_only"] = true;
        return calculateMainSkillDps(loadBuild(data, other));
    };
    const bool joy = !b.config.var("your hits per second") &&
                     std::ranges::any_of(b.mods.mods(), [](const Mod& m) {
                         return m.stat == "MachinesJoy" || (m.per && m.per->var == "your hits in the last 2 s");   // Calibrate
                     });
    double hits = 0.0;
    for (const char* kind : {"active", "passive"})
        for (const auto& slot : arr(skills, kind)) {
            const std::string name = slot.is_object() && slot.value("enabled", true) ? slot.value("name", "") : "";
            const nlohmann::json* card = name.empty() || name == b.main.name ? nullptr : data.skill(name);
            if (!card) continue;
            if (joy && slot.value("full_dps", false) && !(cardTags(*card) & bit(SkillTag::Summon))) {
                const SkillDpsResult r = workOut(name);
                hits += r.castsPerSecond * r.hitsPerCast;
            }
            if (baseSkillName(name) == "Summon Erosion Magus")
                if (const double taken = workOut(name).erosionTakenFromMinions; taken > 0.0) {
                    Mod m;
                    m.stat = "DamageTaken";
                    m.type = ModType::Additional;
                    m.value = taken;
                    m.damageTypes = bit(DamageType::Erosion);
                    m.source = "Bleak Grass";
                    b.mods.add(std::move(m));
                }
        }
    if (joy) b.config.vars["your hits per second"] = hits;
}

// Frost Spike: Offshoot, "+20 Max Frostbite Rating for 2 s after using the supported skill": the rating is yours, so a Frost Spike in
// another slot that is being used gives it to the skill worked out too (issue #79). The same buff on several skills counts once, as the
// skill's own does. ASSUMED: a skill you or its Activation Medium uses is used again within the 2 s; triggered casts are not uses.
void LoadContext::offshootRating() {
    const auto offshoot = [](const Mod& m) { return m.stat == "FrostbiteRating" && m.source.starts_with("Support: Frost Spike: Offshoot"); };
    if (std::ranges::any_of(b.mods.mods(), [&](const Mod& m) { return offshoot(m) && m.skillScope == b.main.name; })) return;
    const bool moving = b.config.flags.contains("standing still while attacking") && !b.config.flag("standing still while attacking");
    for (const auto& slot : arr(skills, "active")) {
        if (!slot.is_object() || !slot.value("enabled", true) || !slotUsed(slot)) continue;
        if (moving && mediumUses(mediumOf(arr(slot, "supports")))) continue;   // they use the skill only while you stand still
        const auto it = std::ranges::find_if(b.mods.mods(), [&](const Mod& m) { return offshoot(m) && m.skillScope == slot.value("name", ""); });
        if (it == b.mods.mods().end()) continue;
        Mod shared = *it;
        shared.skillScope.clear();
        b.mods.add(std::move(shared));
        return;
    }
}

// Royal Arsenal (owner, 2026-12-23): a Magnificent or Noble Support Skill is activated when it is equipped and supports a
// skill; Ranger of Glory's Special Ammo slots count too, those the picked traits open.
void LoadContext::activatedSupports() {
    double magnificent = 0.0, noble = 0.0;
    auto count = [&](const nlohmann::json& support) {
        const std::string name = support.is_string() ? support.get<std::string>() : support.is_object() ? support.value("name", "") : "";
        if (name.ends_with("(Magnificent)")) magnificent += 1.0;
        if (name.ends_with("(Noble)")) noble += 1.0;
    };
    for (const char* kind : {"active", "passive"})
        for (const auto& slot : arr(skills, kind))
            if (slot.is_object() && !slot.value("name", "").empty() && slot.value("enabled", true))
                for (const auto& s : arr(slot, "supports")) count(s);
    if (build.contains("traits") && build["traits"].is_object() && build["traits"].value("tree", "") == "Ranger_of_Glory") {
        std::set<std::string> picked;
        for (const auto& n : arr(build["traits"], "nodes"))
            if (n.is_object()) picked.insert(n.value("name", ""));
        int i = 0;
        for (const auto& slot : arr(build["traits"], "special_ammo"))
            if (picked.contains(i++ < 2 ? "Ammo Expert" : "Well Prepared")) count(slot);
    }
    b.config.vars.try_emplace("activated magnificent support skill", magnificent);
    b.config.vars.try_emplace("activated noble support skill", noble);
}

// Centralized Loading's buff (owner, 2026-12-23): +35% Projectile Damage for 1 s of each cast, and the casts' chance of +2
// Projectile Quantity (mainSkillDpsOnce). Up its 1 s, with Skill Effect Duration, of every 4 s, as the Mobility skill you cast
// (Speed.cpp); of its cooldown on an Activation Medium. Config "centralized loading uptime" sets the share.
void LoadContext::centralizedLoading() {
    for (const auto& slot : arr(skills, "active")) {
        const std::string name = slot.is_object() ? slot.value("name", "") : "";
        if (baseSkillName(name) != "Centralized Loading" || name == b.main.name) continue;
        const nlohmann::json* card = data.skill(name);
        const bool medium = !mediumOf(arr(slot, "supports")).empty();
        if (!card || (!medium && !slot.value("hand_cast", true)) || (!medium && !b.config.flag("used mobility skill recently"))) return;
        const EvalContext ctx{cardTags(*card), 0, &b.config, name, nullptr};
        const double lasts = (1.0 + b.mods.sum(ModType::Increased, {"SkillEffectDuration"}, ctx) / 100.0) * b.mods.more({"SkillEffectDuration"}, ctx);
        const double recovery = (1.0 + b.mods.sum(ModType::Increased, {"CooldownRecoverySpeed"}, ctx) / 100.0) * b.mods.more({"CooldownRecoverySpeed"}, ctx);
        const double every = medium ? 1.0 / std::max(0.01, recovery) : constants::kRecentlySeconds;
        const double up = std::clamp(b.config.varOr("centralized loading uptime", lasts / every), 0.0, 1.0);
        static const Re kDamage(R"(^\+?([\d.]+)% projectile damage$)");
        static const Re kChance(R"(^when casting a horizontal projectile skill, \+?([\d.]+)% chance to \+2 projectile quantity for the skill$)");
        for (const auto& l : levelText(*card, b.skillLevels.contains(name) ? b.skillLevels[name] : kBaseSkillLevel)) {
            const std::string line = l.is_string() ? normalizeText(l.get<std::string>()) : "";
            std::smatch m;
            const bool damage = rxMatch(line, m, kDamage);
            if (!damage && !rxMatch(line, m, kChance)) continue;
            Mod mod;
            mod.stat = damage ? "Damage" : "CentralizedLoadingChance";
            mod.type = damage ? ModType::Increased : ModType::Base;
            mod.value = std::stod(m[1].str()) * up;
            mod.requiredTags = bit(SkillTag::Projectile) | (damage ? TagMask{0} : bit(SkillTag::Horizontal));
            mod.source = name;
            b.mods.add(std::move(mod));
        }
        return;
    }
}

// Another skill's Sentries (owner, 2026-12-05: FUNKIE's Flame Core, cast all the time by Activation Medium: Motionless,
// beside Hammer of Ash): your casts of it are uses of a Sentry Skill (Formation Breaker's Demolisher Charges for the main
// skill) and the Sentries stand by the dummy ("enemies in proximity to Sentries"). Each used Sentry skill (ticked for
// Full DPS or on an Activation Medium) is worked out as its own build; Config "other sentry casts per second" holds the
// sum. Only when the build has a line that reads it; not in other skills' passes.
void LoadContext::otherSentries() {
    if (skills.value("debuffs_only", false) || skills.value("uses_only", false) || skills.contains("real_main") ||
        (b.main.tags & bit(SkillTag::Sentry)) || b.config.var("other sentry casts per second"))
        return;
    const bool reads = std::ranges::any_of(b.mods.mods(), [](const Mod& m) {
        return m.stat == "SentryDemolisherInterval" ||
               std::ranges::any_of(m.conditions, [](const Condition& c) { return c.flag == "sentries near the enemy"; });
    });
    if (!reads) return;
    double casts = 0.0, uses = 0.0;   // uses: without the triggered ones, which bring no Demolisher Charge (owner, 2026-12-26)
    auto add = [&](const nlohmann::json& slot, double rate) {
        casts += rate;
        if (slotUsed(slot)) uses += rate;
    };
    for (const auto& slot : arr(skills, "active")) {
        if (!slot.is_object() || !slot.value("enabled", true)) continue;
        const std::string name = slot.value("name", "");
        const nlohmann::json* card = name.empty() || name == b.main.name ? nullptr : data.skill(name);
        if (!card || !(cardTags(*card) & bit(SkillTag::Sentry))) continue;
        // An Empower skill's Sentry (Archery Bond): a cast every cycle of its buff (empowerUptime), however it is cast.
        if (cardTags(*card) & bit(SkillTag::Empower)) {
            const auto up = std::ranges::find_if(b.buffUptimes, [&](const auto& u) { return u.name == name; });
            if (up != b.buffUptimes.end() && up->uptime > 0.0 && up->cooldown > 0.0) add(slot, 1.0 / up->cooldown);
            continue;
        }
        const nlohmann::json& supports = arr(slot, "supports");
        const bool medium = supports.is_array() && !supports.empty() && supports[0].is_object() &&
                            supports[0].value("name", "").starts_with("Activation Medium");
        if (!slot.value("full_dps", false) && !medium) continue;
        nlohmann::json other = build;
        other["skills"] = skills;
        other["skills"]["main"] = name;
        other["skills"]["real_main"] = realMain.empty() ? b.main.name : realMain;
        // Your casts that place the Sentry are the uses of a Sentry Skill, not the Sentry's attacks (owner, 2026-12-05:
        // Motionless casts Flame Core all the time, at your Cast Speed).
        add(slot, calculateMainSkillDps(loadBuild(data, other)).sentryPlacementsPerSecond);
    }
    if (casts > 0.0) {
        b.config.vars["other sentry casts per second"] = casts;
        b.config.vars["other sentry uses per second"] = uses;
    }
}

// The main skill's "Cast by hand" box off with a Mobility skill cast by hand (owner, 2026-12-04): you cast only that, all the
// time (Groundshaker: Wrathful Vault's jumps), and the main skill only by what its casts trigger (Banishment: Shadow Strike's
// "Triggers the Main Shadow Strike Skill 2 time(s) when casting an Attack Mobility Skill"). The Mobility skill is worked out
// as the skill, as a Full DPS part is (its own hits; the main skill's "Main Skill" lines are not its); SkillDps adds it.
void LoadContext::handMobilitySkill() {
    if (!b.main.neverByHand || skills.value("weapon_stops_main", false) || !b.mobility || skills.contains("real_main") ||
        (b.main.tags & bit(SkillTag::Mobility)))
        return;
    nlohmann::json jumps = build;
    jumps["skills"] = skills;
    jumps["skills"]["main"] = b.mobility->name;
    jumps["skills"]["real_main"] = realMain;
    b.handMobility = std::make_shared<BuildState>(loadBuild(data, jumps));
}

// An Activation Medium that triggers the skill every N s (Rhythm): the skill is never cast by hand (owner, 2026-11-11), so
// it is cast once an interval whatever its Attack or Cast Speed. Synthetic Troop and Spirit Magus skills read the interval
// as their resummons instead (Troops.cpp). Config "triggered casts per second" still sets the rate.
void LoadContext::intervalMedium() {
    if (b.main.tags & (bit(SkillTag::SyntheticTroop) | bit(SkillTag::SpiritMagus))) return;
    // Track with the dummy not Locked On (owner, 2026-12-07): the skill is never cast.
    if (b.main.medium == "Activation Medium: Track" && !b.config.flag("enemy locked on")) {
        b.config.vars.try_emplace("triggered casts per second", 0.0);
        return;
    }
    const EvalContext skillCtx{b.main.tags, 0, &b.config, b.main.name, nullptr};
    if (const double every = b.mods.sum(ModType::Base, {"TriggerEvery"}, skillCtx); every > 0.0)
        b.config.vars.try_emplace("triggered casts per second", 1.0 / every);
    // Wind Rhythm (owner, 2026-11-22): cast on its cooldown, 0.6 s / (1 + Cooldown Recovery Speed), which also takes 85% of
    // the Cast Speed bonuses. ASSUMED: 85% of the increased bonus adds to the increased Cooldown Recovery Speed, and 85%
    // of the additional bonus (their product less 1) is one more additional bonus.
    if (const double cooldown = b.mods.sum(ModType::Base, {"TriggerCooldown"}, skillCtx); cooldown > 0.0) {
        const double share = b.mods.sum(ModType::Base, {"CastSpeedAsTriggerRecovery"}, skillCtx) / 100.0;
        const double recovery =
            (1.0 + (b.mods.sum(ModType::Increased, {"CooldownRecoverySpeed"}, skillCtx) +
                    share * b.mods.sum(ModType::Increased, {"CastSpeed", "Speed"}, skillCtx)) / 100.0) *
            b.mods.more({"CooldownRecoverySpeed"}, skillCtx) * (1.0 + share * (b.mods.more({"CastSpeed", "Speed"}, skillCtx) - 1.0));
        if (recovery > 0.0) b.config.vars.try_emplace("triggered casts per second", recovery / cooldown);
    }
}

// Lock On (owner, 2026-12-07): the dummy is Locked On only while a Track with "Always Locks On" (its T1 roll; T2 rolls
// "Removes Lock On" instead) supports one of the build's skills; then every Track's trigger fires on it. Config flag
// "enemy locked on" sets it.
// Frost Terras under the dummy (owner, 2026-12-07): a slotted Frost Terra, or Ice Lances: Permafrost's on the main
// skill, puts the dummy on one ("enemy on a frost terra", Ice Corrosion's Slow); Permafrost's Terra inflicts its
// Frostbite as another skill's would.
void LoadContext::frostTerraSources() {
    for (const auto& s : arr(skills, "active"))
        if (s.is_object() && s.value("name", "") == "Frost Terra") b.config.flags.try_emplace("enemy on a frost terra", true);
    const EvalContext mainCtx{b.main.tags, 0, &b.config, b.main.name, nullptr};
    for (const Mod& m : b.mods.mods())
        if (m.stat == "PermafrostInterval" && b.mods.applies(m, mainCtx)) {
            b.config.flags.try_emplace("enemy on a frost terra", true);
            if (std::ranges::find(b.externalAilments, "Frostbite") == b.externalAilments.end()) b.externalAilments.push_back("Frostbite");
            break;
        }
}

// Shadow Swamp (owner, 2026-12-07): Shadow Shot's damage at the Swamp's level row, for Splatter's Shadow Shots (scaled by
// the Swamp's lines, CalcContext::shadowSwampHits), and whether Shadow Shot is slotted (it moves the Swamp).
void LoadContext::shadowSwampSources() {
    if (!b.main.swampMoves) return;
    bool slotted = false;
    for (const auto& s : arr(skills, "active"))
        slotted = slotted || (s.is_object() && s.value("name", "") == "Shadow Shot");
    b.config.flags.try_emplace("shadow shot slotted", slotted);
    const nlohmann::json* card = data.skill("Shadow Shot");
    if (!card) return;
    static const Re kDeals(R"(deals (\d+(?:\.\d+)?)-(\d+(?:\.\d+)?) )");
    for (const auto& l : levelText(*card, std::clamp(b.main.level, 1, kBaseSkillLevel))) {
        const std::string line = normalizeText(l.get<std::string>());
        if (std::smatch m; rxSearch(line, m, kDeals)) {
            b.main.shadowShotMin = std::stod(m[1].str());
            b.main.shadowShotMax = std::stod(m[2].str());
            break;
        }
    }
}

void LoadContext::lockOn() {
    bool locked = false;
    for (const auto& slot : arr(skills, "active")) {
        if (!slot.is_object()) continue;
        for (const auto& sup : arr(slot, "supports")) {
            if (!sup.is_object() || sup.value("name", "") != "Activation Medium: Track") continue;
            if (const nlohmann::json* card = data.skill("Activation Medium: Track"))
                for (const std::string& line : activationMediumLines(*card, sup))
                    locked = locked || line.starts_with("Always Locks On");
        }
    }
    b.config.flags.try_emplace("enemy locked on", locked);
}

// Activation Medium: Still Attack: "The supported skill is supported by Lv. 20 Willpower" (its rolled tier): Willpower is
// added to the skill's supports at that level (ASSUMED: with level bonuses, as a gear-granted support's).
void LoadContext::stillAttackWillpower(nlohmann::json& supports) {
    static const Re kWillpower(R"(supported by lv\. (\d+) willpower)", Re::NoCase);
    for (const auto& sup : supports) {
        if (!sup.is_object() || sup.value("name", "") != "Activation Medium: Still Attack") continue;
        const nlohmann::json* card = data.skill(sup.value("name", ""));
        if (!card) return;
        std::smatch m;
        for (const std::string& line : activationMediumLines(*card, sup))
            if (rxSearch(line, m, kWillpower)) {
                supports.push_back({{"name", "Willpower"}, {"level", std::stoi(m[1].str())}});
                return;
            }
    }
}

// Activation Medium: Instruction (owner, 2026-11-22): the main skill, triggered every interval, gains the damage of the
// Instructions it received in that interval, up to the cap, as additional damage. They come from the skills on
// Activation Medium: Critical Strike (N for a crit, at most once an interval: its own calculation's crits a second) or
// Channel (1 for every 2 stacks channeled; ASSUMED: each channelled round is a stack, so its rounds a second). Config
// "instructions per trigger" sets the count. Not in the senders' own passes.
void LoadContext::instructions() {
    if (skills.value("instructions_only", false)) return;
    const EvalContext skillCtx{b.main.tags, 0, &b.config, b.main.name, nullptr};
    double per = 0.0, cap = 0.0;
    for (const Mod& m : b.mods.mods())
        if (m.stat == "InstructionDamage" && b.mods.applies(m, skillCtx)) {
            per += m.value;
            cap = std::max(cap, std::atof(m.group.c_str()));
        }
    const double every = b.mods.sum(ModType::Base, {"TriggerEvery"}, skillCtx);
    if (per <= 0.0) return;
    std::optional<double> count = b.config.var("instructions per trigger");
    std::string from;
    if (!count) {
        double perSecond = 0.0;
        for (const auto& slot : arr(skills, "active")) {
            const std::string name = slot.is_object() ? slot.value("name", "") : "";
            const std::string medium = slot.is_object() ? mediumOf(arr(slot, "supports")) : "";
            if (name.empty() || name == b.main.name ||
                (medium != "Activation Medium: Critical Strike" && medium != "Activation Medium: Channel"))
                continue;
            nlohmann::json other = build;
            other["skills"] = skills;
            other["skills"]["main"] = name;
            other["skills"]["real_main"] = realMain.empty() ? b.main.name : realMain;
            other["skills"]["instructions_only"] = true;
            const BuildState state = loadBuild(data, other);
            const SkillDpsResult r = calculateMainSkillDps(state);
            const EvalContext senderCtx{state.main.tags, 0, &state.config, name, nullptr};
            double sent = 0.0;
            for (const Mod& m : state.mods.mods()) {
                if (!state.mods.applies(m, senderCtx)) continue;
                if (m.stat == "InstructionsOnCrit") {
                    const double crits = r.castsPerSecond * r.hitsPerCast * r.tangles * std::clamp(r.critChance, 0.0, 1.0);
                    const double interval = std::atof(m.group.c_str());
                    sent += m.value * (interval > 0.0 ? std::min(crits, 1.0 / interval) : crits);
                } else if (m.stat == "InstructionsPerChannelStack") {
                    sent += m.value * r.castsPerSecond;
                }
            }
            if (sent > 0.0) from += (from.empty() ? "" : ", ") + std::format("{} {:.2f}/s", name, sent);
            perSecond += sent;
        }
        count = perSecond * every;
    }
    const double bonus = std::min(cap > 0.0 ? cap : per * *count, per * *count);
    b.config.vars["instructions per trigger"] = *count;
    if (bonus > 0.0)
        addLine(b, std::format("+{:g}% additional damage for the supported skill", bonus),
                "Activation Medium: Instruction (" + std::format("{:.2f}", *count) + " Instructions" + (from.empty() ? "" : ": " + from) + ")",
                {.scope = b.main.name});
}

// Nether King's Divinity (Banishment: Spell Burst): "When Spell Burst is fully charged, triggers the Main Spell Skill ... and
// attempts to activate the Main Spell Skill's Spell Burst" works as Activation Medium: Burst Activation (owner,
// 2026-12-10): the main skill is cast by it alone. ASSUMED: a Medium on the skill adds no casts of its own.
void LoadContext::fullBurstTrigger() {
    const EvalContext ctx{b.main.tags, 0, &b.config, b.main.name, nullptr};
    const bool slate = (b.main.tags & bit(SkillTag::Main)) && b.mods.flag("FullBurstTriggersMain", ctx);
    // The Medium casts it with the slot's "Cast by hand" box off too (owner, 2026-12-10).
    if ((!slate && !b.main.triggerCanBurst) || !(b.main.tags & bit(SkillTag::Spell)) ||
        b.mods.sum(ModType::Base, {"MaxSpellBurst"}, ctx) < 1.0)
        return;
    b.main.autoCast = b.main.triggerCanBurst = true;
    b.main.neverByHand = false;   // the "Cast by hand" box changes nothing then
}

// Solid River: "When Burst Charge Recovery Speed is at least 240% of the base value, reaching the Max Spell Burst Charge triggers
// the Main Skill ... and attempts to activate the Main Spell Skill's Spell Burst" works as Burst Activation too (owner,
// 2026-12-31), from that Charge Speed on: the skill is worked out as triggered, and stays so when its Charge Speed reaches the line's.
// ASSUMED: "of the base value" counts every bonus, additional ones and Play Safe's share of Cast Speed included, but not charge gained
// on casts. Below it, nothing changes. Runs last, with every line in.
void LoadContext::burstTriggerAtSpeed() {
    const EvalContext ctx{b.main.tags, 0, &b.config, b.main.name, nullptr};
    const double at = b.mods.sum(ModType::Base, {"FullBurstTriggersMainAt"}, ctx);
    if (at <= 0.0 || b.main.triggerCanBurst || !(b.main.tags & bit(SkillTag::Main)) || !(b.main.tags & bit(SkillTag::Spell)) ||
        b.mods.sum(ModType::Base, {"MaxSpellBurst"}, ctx) < 1.0)
        return;
    BuildState triggered = b;
    triggered.main.autoCast = triggered.main.triggerCanBurst = triggered.mainTriggered = true;
    triggered.main.neverByHand = false;
    b.main.burstTriggerAt = at;
    b.main.burstTriggerSpeed = calculateMainSkillDps(triggered).spellBurstChargeSpeed;
    if (b.main.burstTriggerSpeed < at - 1e-6) return;
    b.main.autoCast = b.main.triggerCanBurst = true;
    b.main.neverByHand = false;
}

// Whether anything triggers the build's own main skill: Kitty Express' stacks come only from that (owner, 2026-12-05). Its
// Activation Medium or another support on it, a worn or talent line that says so ("Triggers the Main Active Skill every 1.5 s",
// Solid River's burst once fast enough: read from the text, as some are inert), Miraculous Gain, Vendetta, Firepower Coverage's own throws.
// A line that names a kind ("the Main Spell Skill") needs that kind. Whether it fires often enough to hold the stacks is ASSUMED.
void LoadContext::mainTriggers() {
    if (std::ranges::none_of(b.mods.mods(), [](const Mod& m) { return m.stat == "FelineStimulantSource"; })) return;
    const nlohmann::json* card = data.skill(realMain);
    TagMask tags = (card ? cardTags(*card) : 0) | bit(SkillTag::Active) | bit(SkillTag::Main);
    for (const auto& slot : arr(skills, "active")) {
        if (!slot.is_object() || slot.value("name", "") != realMain) continue;
        const nlohmann::json& supports = arr(slot, "supports");
        tags = withSupportTags(data, tags, supports);
        b.mainTriggered = mediumTriggers(mediumOf(supports)) || std::ranges::any_of(supports, [&](const nlohmann::json& s) {
            const nlohmann::json* support = s.is_object() ? data.skill(s.value("name", "")) : nullptr;
            return support && triggersSupported(*support);
        });
    }
    const auto has = [&](SkillTag t) { return (tags & bit(t)) != 0; };
    if (b.vendetta.cooldown > 0.0 && has(SkillTag::Attack) && has(SkillTag::Melee) && !has(SkillTag::Channeled) && !has(SkillTag::Mobility))
        b.mainTriggered = true;
    const EvalContext ctx{tags, 0, &b.config, realMain, nullptr};
    if (b.mods.flag("MiraculousGain", ctx) || b.mods.flag("AutoThrowBombs", ctx)) b.mainTriggered = true;
    static const Re kTriggersMain(R"(\btriggers? (?:the |a )?((?:[a-z]+ )*)main ((?:[a-z]+ )*)skill\b)");
    for (const auto& line : b.lines) {
        if (b.mainTriggered) return;
        if (line.error.starts_with("inactive")) continue;
        const std::string text = normalizeText(line.line);
        std::smatch m;
        if (!rxSearch(text, m, kTriggersMain)) continue;
        const std::string kind = m[1].str() + m[2].str();
        bool fits = !text.ends_with("when casting an attack mobility skill") || b.attackMobility;
        if (b.main.burstTriggerAt > 0.0 && !b.main.triggerCanBurst && text.starts_with("when burst charge recovery speed")) fits = false;
        for (const auto& [word, tag] : {std::pair{"spell ", SkillTag::Spell}, {"attack ", SkillTag::Attack}, {"melee ", SkillTag::Melee},
                                        {"sentry ", SkillTag::Sentry}, {"summon ", SkillTag::Summon}, {"shadow strike ", SkillTag::ShadowStrike}})
            if (kind.find(word) != std::string::npos && !has(tag)) fits = false;
        b.mainTriggered = fits;
    }
}

void LoadContext::spellBurstSkillUses() {
    if (!skills.value("uses_only", false) &&
        std::ranges::any_of(b.mods.mods(), [](const Mod& m) { return m.stat == "SpellBurstChargeOnCast"; })) {
        std::vector<std::string> others;
        if (!realMain.empty() && realMain != b.main.name) others.push_back(realMain);
        for (const auto& slot : arr(skills, "active")) {
            if (!slot.is_object() || !slot.value("full_dps", false)) continue;
            const std::string name = slot.value("name", "");
            if (!name.empty() && name != b.main.name && std::ranges::find(others, name) == others.end()) others.push_back(name);
        }
        for (const std::string& name : others) {
            nlohmann::json other = build;
            other["skills"] = skills;
            other["skills"]["main"] = name;
            other["skills"]["real_main"] = realMain;
            other["skills"]["uses_only"] = true;
            b.otherSkillUses.push_back(std::make_shared<BuildState>(loadBuild(data, other)));
        }
    }
}

} // namespace tob::load
