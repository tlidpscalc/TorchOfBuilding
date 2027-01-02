// Synthetic Troops and Spirit Magi: troop counts, Bond, Command and the troops' Life, Merging Stream.
// Steps of LoadContext::run (Build.cpp), in its order; LoadContext.h holds what they share.

#include "CommandTicks.h"
#include "LoadContext.h"
#include "tob/Constants.h"
#include "tob/MinionDefence.h"

#include <format>

namespace tob::load {

namespace {

// Synthetic Troops a troop skill summons (owner, 2026-11-03): the "summons up to N" of its level, plus "+N to Max
// Summonable Synthetic Troops", or the "fixed at N"; at most 6 in a map (tlidb Synthetic Troop manual). Mechanical
// Modification halves the count once, rounding up, after the map's cap (owner, 2026-11-03: 6 becomes 3). ASSUMED: never
// fewer than 1.
constexpr int kMaxSyntheticTroopsInMap = 6;

constexpr int kSupportSlots = 5;
// A troop skill's lines at its level; Summon Grim Phantom has no level table on tlidb, only its card's last block.
nlohmann::json troopText(const nlohmann::json& card, int level) {
    nlohmann::json text = levelText(card, level);
    const auto& description = arr(card, "description");
    if (text.empty() && !description.empty() && description.back().is_array()) text = description.back();
    return text;
}
int troopCount(const BuildState& b, const nlohmann::json& card, int level) {
    static const Re kUpTo(R"(summons up to (\d+) minions)", Re::NoCase);
    int count = 1;
    for (const auto& l : troopText(card, level)) {
        std::smatch m;
        const std::string text = l.is_string() ? l.get<std::string>() : "";
        if (rxSearch(text, m, kUpTo)) count = std::max(count, std::stoi(m[1].str()));
    }
    const EvalContext character{0, 0, &b.config, "", nullptr};
    if (const double fixed = b.mods.sum(ModType::Base, {"SyntheticTroopsFixed"}, character); fixed > 0.0)
        count = static_cast<int>(fixed);
    else count = std::max(1, count + static_cast<int>(b.mods.sum(ModType::Base, {"MaxSyntheticTroops"}, character)));
    count = std::min(count, kMaxSyntheticTroopsInMap);
    // Mechanical Modification's line is on whichever troop skill it supports, and halves all of them.
    if (std::ranges::any_of(b.mods.mods(), [](const Mod& m) { return m.stat == "HalveSyntheticTroops"; })) count = (count + 1) / 2;
    if (b.mods.flag("OneMinionPerTroopSkill", character)) count = 1;   // Contained Mind
    return count;
}

// Command (tlidb Synthetic Troop manual; owner, 2026-11-03: worked out from its sources): from -100 to 100, it returns
// toward 0 by 13 a second, +7 for every whole 10 points. Measured frame by frame from the owner's recording (2026-11-04):
// it moves in 0.1 s ticks, each taking off a tenth of the return, then adding a tenth of the gain, so a gain of 38 flickers
// 40, 36, 39, 36 with a 7-tick cycle. Within a tick it shows the lower value for two thirds of the time. ASSUMED: hits see
// that time average. A gain of 13 or less holds nothing. Bursts ("Gains 19.5 Command", Dark Gate's Euphoria) come once per
// their skill's cooldown (owner).
double averageCommand(double gainPerSecond, double cap, const std::vector<CommandBurst>& bursts, double returnScale) {
    if (cap <= 0.0 || (bursts.empty() && gainPerSecond <= command::kReturn * returnScale)) return 0.0;
    constexpr int kSettleTicks = 1200, kTicks = 2400;
    double value = 0.0, total = 0.0;
    std::vector<double> next(bursts.size(), 0.0);
    for (int tick = 0; tick < kSettleTicks + kTicks; ++tick) {
        const double t = tick * command::kTick;
        double burst = 0.0;
        for (std::size_t i = 0; i < bursts.size(); ++i)
            if (bursts[i].interval > 0.0 && t >= next[i]) {
                burst += bursts[i].amount;
                next[i] += bursts[i].interval;
            }
        const double low = command::tick(value, gainPerSecond, burst, cap, returnScale);
        if (tick >= kSettleTicks) total += low + (value - low) * command::kShareAfterGain;
    }
    return total / kTicks;
}

// A troop skill's minions (minions.json) on the main skill: their skills, the table's damage at the skill's level and
// crit, and the troop count. A minion skill cast when you cast the troop skill (Grim Phantom's "cast Destructive Light
// Cannon") counts at your recasts (owner, 2026-11-03; SkillDps). A gap closer is left out, used only when far from the
// enemy, never on the dummy (owner, 2026-11-03: Machine Guards only use Overpower): by the owner's rule of thumb, a
// cooldown under 1 s. Skills with a long cooldown are cast when ready, the other skill in between, gap closer or not.
// The card's own conversion and ailment lines count for that skill (Frostclaw's 99% Cold to Fire, Sin of the Fallen's
// Wilt).
void loadMinionSupports(BuildState& b, const GameData& data) {
    MainSkill& s = b.main;
    static const Re kSupports(R"(^supports (\w+) skills\.?$)");
    for (const Mod& mod : b.mods.mods()) {
        if (!mod.source.starts_with("Support: ") || mod.skillScope != s.name || s.minions.troopSupportTags.contains(mod.source)) continue;
        const std::string name = mod.source.substr(9, mod.source.rfind(" (") - 9);
        TagMask tag = 0;
        if (const nlohmann::json* support = data.skill(name))
            for (const auto& block : arr(*support, "description"))
                for (const auto& l : block)
                    if (const std::string text = l.is_string() ? normalizeText(l.get<std::string>()) : ""; !text.empty())
                        if (std::smatch sm; rxMatch(text, sm, kSupports))
                            if (const auto t = skillTagFromString(sm[1].str())) tag = bit(*t);
        s.minions.troopSupportTags[mod.source] = tag;
    }
}

void loadTroops(BuildState& b, const GameData& data, const nlohmann::json& card) {
    MainSkill& s = b.main;
    const nlohmann::json& minions = data.minions;
    const nlohmann::json& troops = obj(minions, "troops");
    const auto troop = troops.find(card.value("name", ""));
    if (troop == troops.end()) return;
    const nlohmann::json& table = obj(minions, "synthetic_troop");
    const nlohmann::json& fixed = obj(table, "fixed");
    s.minions.critRating = fixed.value("Critical strike rating", 0.0);
    s.minions.critDamage = fixed.value("Critical strike damage", 150.0);
    for (const auto& row : arr(table, "levels"))
        if (row.value("level", 0) == std::clamp(s.level, 1, kBaseSkillLevel)) s.minions.baseDamage = row.value("damage", 0.0);
    std::string cardText;
    for (const auto& block : arr(card, "description"))
        for (const auto& l : block.is_array() ? block : nlohmann::json::array({block}))
            if (l.is_string()) cardText += normalizeText(l.get<std::string>()) + " | ";
    static const Re kDeals(R"(deals (?:attack |spell |persistent )?(physical|fire|cold|lightning|erosion) damage equal to ([\d.]+)% (?:of )?base damage)",
                                   Re::NoCase);
    const nlohmann::json& skills = obj(minions, "skills");
    for (const auto& n : arr(*troop, "minion_skills")) {
        const std::string name = n.get<std::string>();
        const auto it = skills.find(name);
        if (it == skills.end()) continue;
        MainSkill::MinionSkill m{name, cardTags(*it)};
        m.withSummon = cardText.find("and cast " + normalizeText(name)) != std::string::npos;
        static const Re kPersistent(R"(deals persistent \w+ damage equal to)");
        const nlohmann::json& stats = obj(*it, "stats");
        if (stats.contains("Cast Speed")) m.castSpeed = std::stod(stats["Cast Speed"].get<std::string>());
        if (stats.contains("Main Stat")) {
            static const Re kStat(R"([A-Za-z]+)");
            const std::string text = stats["Main Stat"].get<std::string>();
            for (std::sregex_iterator i(text.begin(), text.end(), kStat.regex()), end; i != end; ++i) m.mainStats.push_back(i->str());
        }
        if (stats.contains("Cooldown")) m.cooldown = std::atof(stats["Cooldown"].get<std::string>().c_str());
        m.addedDamageEffectiveness = it->value("added_damage_effectiveness", 100.0) / 100.0;
        static const Re kCount(R"((\d+) (?:consecutive )?(?:waves|projectiles?|beams?)(?![a-z]))");
        static const Re kFalloff(R"(shotgun effect falloff coefficient is ([\d.]+)%)");
        static const Re kBuffLasts(R"(\. lasts (?:for )?([\d.]+) ?s$)");
        static const Re kDealt(" damage dealt");
        static const Re kNext(R"(^\+([\d.]+)% additional damage for the next (.+?) cast after casting this skill$)");
        double count = 1.0, falloff = -1.0;
        for (const auto& block : arr(*it, "description"))
            for (const auto& l : block) {
                std::smatch dm;
                const std::string text = l.is_string() ? l.get<std::string>() : "";
                const std::string normalized = normalizeText(text);
                if (rxSearch(normalized, dm, kFalloff)) falloff = std::stod(dm[1].str());
                if (count <= 1.0 && rxSearch(normalized, dm, kCount)) count = std::stod(dm[1].str());
                if (rxMatch(normalized, dm, kNext)) {
                    m.nextBonusPct = std::stod(dm[1].str());
                    m.nextSkill = dm[2].str();
                }
                // "Gains a buff when casting this skill: +50% additional damage dealt. Lasts 5 s": on the troop for its
                // share of the time (owner, 2026-11-03). Its damage and crit lines; Skill Area and Max Damage do nothing.
                if (normalized.starts_with("gains a buff when casting this skill:")) {
                    std::string buff = rxReplace(normalized, kBuffLasts, " for $1 s");
                    buff = rxReplace(buff, kDealt, " damage");
                    for (const Mod& mod : parseModLine(buff, "Minion skill: " + name).mods)
                        if (mod.castBuffSeconds > 0.0 && (mod.stat == "Damage" || mod.stat == "HitDamage" ||
                                                          mod.stat == "CritRating" || mod.stat == "CritDamage"))
                            m.buffs.push_back(mod);
                }
                // Firebird: a stack a cast on the dummy (owner, 2026-12-23).
                static const Re kFirebird(R"(^for every enemy hit by the projectiles fired by this skill, gains 1 stack of a buff: (adds [\d.]+% of \w+ damage as \w+ damage)\. stacks up to (\d+) times?(?:\(s\))?\. lasts (?:for )?([\d.]+) ?s$)");
                if (rxMatch(normalized, dm, kFirebird))
                    for (const Mod& mod : parseModLine(dm[1].str(), "Minion skill: " + name).mods)
                        m.hitStacks.push_back({MainSkill::MinionSkill::HitStacks::By::Cast, mod, std::stod(dm[3].str()), std::stod(dm[2].str())});
                // Its own lines: "+100% Wilt Chance for this skill and adds 5 - 5 Base Wilt Damage" is two.
                static const Re kAndAdds(R"( and (adds .+)$)");
                if (!normalized.ends_with(":") && !normalized.starts_with("gains a buff") && !rxSearch(text, kDeals)) {
                    std::vector<std::string> parts{normalized};
                    if (rxSearch(normalized, dm, kAndAdds)) parts = {normalized.substr(0, dm.position(0)), dm[1].str()};
                    for (const std::string& part : parts)
                        for (const Mod& mod : parseModLine(part, "Minion skill: " + name).mods)
                            if (mod.stat == "ConvertDamage" || mod.stat == "AilmentChance" || mod.stat == "AilmentBaseMin" ||
                                mod.stat == "AilmentBaseMax" || mod.stat == "CannotInflictWilt" ||
                                // Destructive Light Cannon: "For every 1 Beam(s), this skill +21.5% additional damage".
                                (mod.stat == "Damage" && mod.per && mod.per->var == "additional beams") ||
                                // Flickering Shadow: "+75% additional damage ... when hitting a Wilted enemy".
                                (mod.stat == "Damage" && normalized.find("when hitting a wilted enemy") != std::string::npos))
                                m.own.push_back(mod);
                }
                if (rxSearch(normalized, kPersistent)) m.persistent = true;
                if (m.baseDamagePct <= 0.0 && rxSearch(text, dm, kDeals)) {
                    if (const auto t = damageTypeMaskFromString(normalizeText(dm[1].str())))
                        for (DamageType d : kAllDamageTypeList)
                            if (*t == bit(d)) m.damageType = d;
                    m.baseDamagePct = std::stod(dm[2].str());
                }
            }
        if (falloff >= 0.0 && count > 1.0) {
            m.hits = 1.0 + (count - 1.0) * (1.0 - falloff / 100.0);
            m.rolls = count;
        }
        if (falloff >= 0.0 && normalizeText(it->dump()).find("the beams fired by the skill can hit the same enemy") != std::string::npos)
            m.beamCoefficient = 1.0 - falloff / 100.0;
        constexpr double kGapCloserCooldown = 1.0;
        if (m.baseDamagePct > 0.0 && !(m.cooldown > 0.0 && m.cooldown < kGapCloserCooldown)) s.minions.skills.push_back(m);
    }
    loadMinionSupports(b, data);
    // "+95% additional damage for the Destructive Light Cannon cast by Minions summoned by the supported skill": that skill only.
    for (MainSkill::MinionSkill& m : s.minions.skills)
        for (const Mod& mod : b.mods.mods())
            if (mod.stat == "NamedMinionSkillDamage" && mod.skillScope == s.name && mod.group == normalizeText(m.name)) {
                Mod own = mod;
                own.stat = "Damage";
                own.group.clear();
                m.own.push_back(std::move(own));
            }
    // Moto's Charge Calling (owner, 2026-11-10; docs/review/moto-charge-calling-questions.md 1-8): held up all fight; its
    // troops never use their skills, each explodes once within 1 s of its summon: Self-Destruct, a skill every troop
    // gains, one Physical hit of 115% of Base Damage (tlidb: Attack, Melee, Physical, Area; Strength, Dexterity,
    // Intelligence), crits, Double Damage and ailments as any troop skill. Its own lines ("+44% additional Self-Destruct
    // Damage") are multipliers on it alone.
    if (b.mods.flag("ChargeCalling", EvalContext{0, 0, &b.config, "", nullptr})) {
        MainSkill::MinionSkill m{"Self-Destruct", bit(SkillTag::Attack) | bit(SkillTag::Melee) | bit(SkillTag::Physical) | bit(SkillTag::Area)};
        m.damageType = DamageType::Physical;
        m.baseDamagePct = 115.0;
        m.selfDestruct = true;
        m.mainStats = {"Strength", "Dexterity", "Intelligence"};
        for (const Mod& mod : b.mods.mods())
            if (mod.stat == "SelfDestructDamage") {
                Mod own = mod;
                own.stat = "Damage";
                m.own.push_back(std::move(own));
            }
        // Spider Egg (owner's clip, 2027-01-01): each explosion's 2 parts both hit the dummy 0.3 s later, at half its damage each,
        // no Shotgun falloff, each with its own crit and Double Damage. ASSUMED: +Split Quantity adds parts that hit as well.
        const EvalContext supported{s.tags, 0, &b.config, s.name, nullptr};
        if (const double split = b.mods.sum(ModType::Base, {"SelfDestructSplits"}, supported); split > 0.0) {
            const double parts = split + std::max(0.0, b.mods.sum(ModType::Base, {"SplitQuantity"}, supported));
            m.hits = 1.0 + parts * std::max(0.0, 1.0 + b.mods.sum(ModType::Base, {"SelfDestructSplitDamage"}, supported) / 100.0);
            m.rolls = 1.0 + parts;
            m.tags |= bit(SkillTag::Parabolic) | bit(SkillTag::Projectile);
        }
        // Huge Ember Automaton explodes with Searing Crush's "+50% additional damage dealt" on it, the first troop too (clip of
        // 2027-01-01: hits of 1.5 times those without it). ASSUMED: it has the buff from its summon on. Not High Court
        // Covenant's (God of Swords: crits stay x1.65) nor Impaling Thrust's (Punisher), clips of the same day.
        for (const MainSkill::MinionSkill& lost : s.minions.skills)
            if (lost.name == "Searing Crush")
                for (Mod buff : lost.buffs) {
                    buff.castBuffSeconds = 0.0;
                    m.own.push_back(std::move(buff));
                }
        s.minions.skills = {std::move(m)};
        // Tendonslicer's "+10% damage taken by the enemy from the supported skill" never reaches it, only its Physical Damage
        // (owner, 2027-01-01: plain hits of 1.6M fall to 1.3-1.4M without the support; why is not known).
        for (Mod& mod : b.mods.mutableMods())
            if (mod.stat == "DamageTaken" && mod.skillScope == s.name) mod.value = 0.0;
    }
    s.minions.troops = troopCount(b, card, s.level);
    s.minions.troopsAutoSummon = cardText.find("automatically summons") != std::string::npos;
    if (levelText(card, s.level).empty()) addLines(b, troopText(card, s.level), "Skill: " + s.name, {.scope = s.name});
}

// A Spirit Magus on the main skill (tlidb Spirit Magus manual; owner, 2026-11-04: the same rules as Synthetic Troops): its
// Base, Enhanced and Empower Skills from their cards at the Summon skill's level (as troops; Spirit Magus and Minion Skill
// Level lines raise it, owner), the Spirit Magus table's Base Damage. Growth starts at 100 and items and Empower Skills add
// to it (owner, 2026-11-04), at most 1000; Config "spirit magus growth" sets it. It sets the Stage, 1 at 100 up to 5 at 500;
// "When at Stage N" card lines count from that Stage. An Empower Skill's Growth (Nourishment of Life) lasts as long as the
// skill and drops after it (owner): `empowerDown` works the build out without it (BuildState::Magi::empowerDown). The
// card's strikes and a spike's explosion all land, and Elemental Duo adds a second Magus (owner, 2026-11-04). ASSUMED: at
// most 2 in a map; Empower Effect scales the Growth, as the Euphoria's other lines; the Ultimate stays out until Iris's
// Full Bloom is modelled. An Enhanced proc lands its hits across one use's time (dummy clips, 2026-11-04, ASSUMED): twice
// the card's hits, three for Thunderlight Arrow; SkillDps takes off the use that back-to-back procs share. Left out until
// ruled: Gold Rush's boss bonus (the dummy is an Elite), Withering Payback's triggers,
// Thunderlight Arrow's Projectile Quantity bonus. Owner, 2026-12-23: Rock Blast counts the dummy as 5 enemies; Permafrost Cast's
// +1% per 3 Frostbite Rating reads the rating on the dummy; Blazing Spin's and Bleak Grass' stacks come from the hit rate.
// Permafrost Cast's own Frostbite is on the dummy from Stage 2 (the owner's clip: x1.10, the base rating of 10; ASSUMED: all the time).
constexpr double kBaseMagusGrowth = 100.0, kMaxMagusGrowth = 1000.0;
constexpr int kMaxSpiritMagiInMap = 2;
// "Blazing Spin: hitting an enemy ... grants a stack", "Each stack of the buff +14% Critical Strike Damage for 2 s, stacking up
// to 15", Bleak Grass' "+4% additional Erosion Damage (multiplies) for 2 s ... Stacks up to 4". True when the line was one.
bool magusHitStacks(MainSkill::MinionSkill& m, const std::string& n, double duration) {
    using By = MainSkill::MinionSkill::HitStacks::By;
    static const Re kBuff(R"(^each stack of the buff \+?([\d.]+)% critical strike damage for ([\d.]+) ?s, stacking up to (\d+) times?(?:\(s\))?$)");
    static const Re kTaken(R"(^enemies take \+?([\d.]+)% additional erosion damage \(multiplies\) for ([\d.]+) ?s after being hit by the skill\. stacks up to (\d+) times?(?:\(s\))?$)");
    std::smatch sm;
    const bool buff = rxMatch(n, sm, kBuff);
    if (!buff && !rxMatch(n, sm, kTaken)) return false;
    Mod mod;
    mod.stat = buff ? "CritDamage" : "DamageTaken";
    mod.type = buff ? ModType::Base : ModType::Additional;
    mod.value = std::stod(sm[1].str());
    if (!buff) mod.damageTypes = bit(DamageType::Erosion);
    mod.source = "Minion skill: " + m.name;
    m.hitStacks.push_back({buff ? By::AnyHitWhileUp : By::OwnHitOnEnemy, std::move(mod), std::stod(sm[2].str()), std::stod(sm[3].str()), duration});
    return true;
}

// How many Magi a summon skill can have out: 1, +1 per "Max Summonable" line (Socialite, its own Elemental Duo).
int magusSummonable(const BuildState& b, const std::string& skill) {
    const EvalContext ctx{bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus), 0, &b.config, skill, nullptr};
    double extra = b.mods.sum(ModType::Base, {"MagusSummonable"}, ctx);
    for (const Mod& m : b.mods.mods()) {
        if (m.stat == "MaxSummonableMinions" && m.skillScope == skill) extra += m.value;
        // Wicked: "The number of Max Summonable Minions of the supported skill is fixed at 1".
        if (m.stat == "MaxSummonableFixed" && m.skillScope == skill) return std::max(1, static_cast<int>(m.value));
    }
    return std::max(1, 1 + static_cast<int>(extra));
}
// The map's cap on Spirit Magi, across every summon skill (owner, 2026-11-07): 2, +1 per "Max Spirit Magi In Map" line.
int magiMapCap(const BuildState& b) {
    const EvalContext ctx{bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus), 0, &b.config, "", nullptr};
    // Wicked's "+1 to Max Spirit Magi In Map when a Minion summoned by the supported skill exists": its Magus is out (owner,
    // 2026-12-07).
    double whileOut = 0.0;
    for (const Mod& m : b.mods.mods())
        if (m.stat == "MaxSpiritMagiWhileOut") whileOut += m.value;
    return std::max(1, kMaxSpiritMagiInMap + static_cast<int>(b.mods.sum(ModType::Base, {"MaxSpiritMagi"}, ctx) + whileOut));
}
// What a Magus' canvas supports change in its skills (2026-12-29, their cards).
struct MagusSupportLines {
    // Ice Crusher: "The Enhanced Skill ... will generate 2 additional explosion(s)", each 10% wider: all three hit
    // the same enemy (owner, 2026-12-29).
    double explosions = 0.0;
    double strikeInterval = 0.0;     // Agility: -0.1 s for Lightning Surge's Chains, one every 0.25 s
    bool meltingExplosion = false;   // Flowing Flames: the Fire Magus' Ultimate is another skill
};
// Agility. ASSUMED: the bolt flies as long as before, so its about 8 Chains a cast become 8 x 0.25 / 0.15.
// Melting Explosion (tlidb hover, Lv. 20): one hit of 1912% Base Damage in Molten Rising's place (4 x 637%), "Adds 300-400 Base
// Ignite Damage to this skill". ASSUMED: at lower levels both shrink as Molten Rising's damage does; the same cast and cooldown.
void magusUltimateSupports(MainSkill::MinionSkill& m, const MagusSupportLines& lines) {
    constexpr double kChainInterval = 0.25, kShortest = 0.05, kMoltenRising = 637.0, kMeltingExplosion = 1912.0, kBaseIgnite = 350.0;
    if (m.name == "Lightning Surge" && lines.strikeInterval != 0.0)
        m.hits = m.rolls = m.hits * kChainInterval / std::max(kShortest, kChainInterval + lines.strikeInterval);
    if (m.name == "Molten Rising" && lines.meltingExplosion) {
        m.name = "Melting Explosion";
        Mod ignite;
        ignite.stat = "MinionAilmentBase";
        ignite.group = "ignite";
        ignite.type = ModType::Base;
        ignite.value = kBaseIgnite * m.baseDamagePct / kMoltenRising;
        ignite.source = "Minion skill: " + m.name;
        m.own.push_back(std::move(ignite));
        m.baseDamagePct *= kMeltingExplosion / kMoltenRising;
        m.hits = m.rolls = 1.0;
    }
}
void loadMagus(BuildState& b, const GameData& data, const nlohmann::json& card, bool empowerDown) {
    MainSkill& s = b.main;
    const nlohmann::json& table = obj(data.minions, "spirit_magus");
    const nlohmann::json& fixed = obj(table, "fixed");
    s.minions.critRating = fixed.value("Critical strike rating", 0.0);
    s.minions.critDamage = fixed.value("Critical strike damage", 150.0);
    double hp = 0.0;
    for (const auto& row : arr(table, "levels"))
        if (row.value("level", 0) == std::clamp(s.level, 1, kBaseSkillLevel)) {
            s.minions.baseDamage = row.value("damage", 0.0);
            hp = row.value("hp", 0.0);
        }
    {
        const EvalContext lifeCtx{bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus) | s.tags, 0, &b.config, s.name, nullptr};
        double inc = 0.0, more = 1.0;
        for (const Mod& m : b.mods.mods()) {
            if (m.stat != "MaxLife" || !(m.requiredTags & bit(SkillTag::Minion)) || !b.mods.applies(m, lifeCtx)) continue;
            if (m.type == ModType::Increased) inc += b.mods.effectiveValue(m, lifeCtx);
            else if (m.type == ModType::Additional) more *= 1.0 + b.mods.effectiveValue(m, lifeCtx) / 100.0;
        }
        b.magi.maxLife = hp * (1.0 + inc / 100.0) * more;
    }
    double fromLines = kBaseMagusGrowth + b.mods.sum(ModType::Base, {"MagusGrowth"},
                                                     EvalContext{bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus), 0, &b.config, s.name, nullptr});
    static const Re kEmpowerGrowth(R"(^while the skill lasts, spirit magi within range \+?([\d.]+) initial growth$)");
    for (const BuildState::BuffUptime& buff : b.buffUptimes) {
        const nlohmann::json* other = data.skill(buff.name);
        if (!other || !(cardTags(*other) & bit(SkillTag::Empower)) || buff.uptime <= 0.0) continue;
        const EvalContext ctx{cardTags(*other), 0, &b.config, buff.name, nullptr};
        const double effect = (1.0 + b.mods.sum(ModType::Increased, {"EmpowerEffect"}, ctx) / 100.0) * b.mods.more({"EmpowerEffect"}, ctx);
        for (const auto& l : levelText(*other, b.skillLevels.contains(buff.name) ? b.skillLevels[buff.name] : kBaseSkillLevel)) {
            const std::string n = l.is_string() ? normalizeText(l.get<std::string>()) : "";
            if (std::smatch sm; rxMatch(n, sm, kEmpowerGrowth)) {
                b.magi.empowerUptime = buff.uptime;
                b.magi.empowerGrowthSkill = buff.name;
                b.magi.empowerGrowth = std::stod(sm[1].str()) * effect;
                if (!empowerDown) fromLines += b.magi.empowerGrowth;
            }
        }
    }
    // Artificial Moon (Vigilant Breeze, owner 2026-11-07): +6 Growth for every stack of Breeze, added to the initial Growth.
    // Past Stage 5 it counts for "per Growth" lines only, up to 1000.
    for (const Mod& m : b.mods.mods())
        if (m.stat == "MagusGrowth" && m.per && m.per->var == "breeze stacks") b.magi.growthPerBreeze += m.value;
    b.magi.growthSet = b.config.var("spirit magus growth").has_value();
    // A Stage state's extra Growth (SkillDps averages Breeze and Savage Growth's buff over the time).
    fromLines += b.config.varOr("extra magus growth", 0.0);
    b.magi.growthBase = b.magi.growthSet ? *b.config.var("spirit magus growth")
                                         : fromLines - b.magi.growthPerBreeze * b.config.varOr("breeze stacks", 0.0) -
                                               b.config.varOr("extra magus growth", 0.0);
    const double growth = std::clamp(b.config.varOr("spirit magus growth", fromLines), kBaseMagusGrowth, kMaxMagusGrowth);
    b.config.vars["spirit magus growth"] = growth;
    s.minions.magusStage = std::min(5, static_cast<int>(growth / 100.0));
    b.config.vars["spirit magus stage"] = s.minions.magusStage;
    s.minions.troopsAutoSummon = true;
    // Socialite: +1 Summonable and +1 to the map's cap (owner, 2026-11-04). The cap is the map's, shared by every summon skill
    // (owner, 2026-11-07): BuildState::Magi::inMap.
    const EvalContext magusCtx{bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus), 0, &b.config, s.name, nullptr};
    const auto out = std::ranges::find(b.magi.inMap, s.name, &std::pair<std::string, int>::first);
    s.minions.troops = out != b.magi.inMap.end() ? out->second : std::clamp(magusSummonable(b, s.name), 1, magiMapCap(b));
    int total = 0;
    for (const auto& [name, n] : b.magi.inMap) total += n;
    b.config.vars.try_emplace("spirit magi", b.magi.inMap.empty() ? s.minions.troops : total);

    static const Re kNamed(R"(^(Base Skill|Enhanced Skill|Empower Skill|Ultimate): (.+?)\.?$)");
    static const Re kConverts(R"(^converts 100% of (?:spirit magi's )?physical damage to (\w+) damage(?: for spirit magi)?\.?$)");
    static const Re kDeals(R"(deals (?:attack |spell |persistent )?(physical|fire|cold|lightning|erosion) damage equal to ([\d.]+)% (?:of )?base damage)");
    static const Re kStage(R"(^(?:while the skill lasts, )?when at stage (\d) or higher, (.+)$)");
    static const Re kLasts(R"(^lasts (?:for )?([\d.]+) ?s\.?$)");
    static const Re kStrikes(R"(launches (\d+) strike)");
    static const Re kFalloff(R"(shotgun effect falloff coefficient of this skill is ([\d.]+)%)");
    static const Re kBaseProjectile(R"(^\+(\d+) base projectile quantity for this skill$)");
    static const Re kPerEnemy(R"(^(?:for each enemy within [\d.]+ ?m, )?\+?([\d.]+)% additional damage(?: for each enemy affected\. stacks up to \d+ times?| and .+)$)");
    std::vector<Mod> converts;
    std::vector<std::pair<std::string, std::string>> named;
    for (const auto& block : arr(card, "description"))
        for (const auto& l : block) {
            const std::string raw = l.is_string() ? l.get<std::string>() : "";
            const std::string n = normalizeText(raw);
            std::smatch sm;
            if (rxMatch(raw, sm, kNamed)) named.emplace_back(normalizeText(sm[1].str()), sm[2].str());
            if (rxMatch(n, sm, kConverts) && converts.empty())
                converts = parseModLine("Converts 100% of Physical Damage to " + sm[1].str() + " Damage", "Minion skill: " + s.name).mods;
        }
    // Only Full Bloom unlocks the Ultimate, and only Gentle Zephyr gives Full Bloom (owner, 2026-11-04). On the dummy it stays up:
    // the count of 10 stacks does not reset and keeps building.
    const bool fullBloom = b.mods.sum(ModType::Base, {"FullBloom"}, magusCtx) > 0.0;
    // Vigilant (owner, 2026-11-07): you control a Merged Magus, and its Ultimate unlocks. You choose whether to use its Empower Skill
    // and Ultimate on cooldown (Config "merged magus uses empower" / "... ultimate", on by default). Soft Storm's triggered Ultimate
    // needs no choice.
    b.magi.vigilant = b.mods.sum(ModType::Base, {"VigilantBreeze"}, magusCtx) > 0.0 && b.config.flag("in vigilant") &&
                 !b.config.flag("magus not merged") &&
                 (b.magi.merged.empty() || b.magi.merged == s.name || b.mods.sum(ModType::Base, {"AllMerged"}, magusCtx) > 0.0);
    const bool softStorm = b.magi.vigilant && b.mods.sum(ModType::Base, {"SoftStormEvery"}, magusCtx) > 0.0;
    // Malignant with Frequent Quake (owner, 2026-12-07): the Empower Skill's triggers are the Ultimate, which then needs no
    // Full Bloom; the Magus does not use it itself unless something else unlocks it. The Empower Skill's +/-X% additional
    // duration (Frequent Quake's tier line) lengthens its buff.
    double triggersUltimate = 0.0, triggerInterval = 0.0, empowerDuration = 1.0;
    MagusSupportLines canvas;
    for (const Mod& mod : b.mods.mods()) {
        if (mod.skillScope != s.name) continue;
        if (mod.stat == "MagusTriggersUltimate") triggersUltimate = 1.0;
        if (mod.stat == "MagusEnhancedExplosions") canvas.explosions += mod.value;
        if (mod.stat == "MagusStrikeInterval") canvas.strikeInterval += mod.value;
        if (mod.stat == "MagusMeltingExplosion") canvas.meltingExplosion = true;
        if (mod.stat == "MagusTriggerInterval") triggerInterval = mod.value;
        if (mod.stat == "MagusEmpowerDuration" && (mod.group.empty() || s.minions.magusStage >= std::stoi(mod.group))) empowerDuration *= std::max(0.0, 1.0 + mod.value / 100.0);
    }
    double heavyArrow = 0.0;   // Heavy Arrow: the Enhanced Skill's hits with its extra Projectiles over those without
    for (const auto& [kind, name] : named) {
        const bool ultimateUnlocked = fullBloom || (b.magi.vigilant && (b.config.flag("merged magus uses ultimate") || softStorm));
        const bool triggeredOnly = kind == "ultimate" && !ultimateUnlocked && triggersUltimate > 0.0 && triggerInterval > 0.0;
        if (kind == "ultimate" && !ultimateUnlocked && !triggeredOnly) continue;
        if (kind == "empower skill" && b.magi.vigilant && !b.config.flag("merged magus uses empower")) continue;
        // The Fire Magus card says "Rising Molten", its own card "Molten Rising".
        const nlohmann::json* skill = data.skill(name == "Rising Molten" ? "Molten Rising" : name);
        if (!skill) continue;
        MainSkill::MinionSkill m{skill->value("name", name), cardTags(*skill)};
        m.enhanced = kind == "enhanced skill";
        m.ultimate = kind == "ultimate";
        const bool empower = kind == "empower skill";
        m.empower = empower;
        m.triggeredOnly = triggeredOnly;
        const nlohmann::json& stats = obj(*skill, "stats");
        if (stats.contains("Cast Speed")) m.castSpeed = std::stod(stats["Cast Speed"].get<std::string>());
        if (stats.contains("Cooldown")) m.cooldown = std::atof(stats["Cooldown"].get<std::string>().c_str());
        if (stats.contains("Main Stat")) {
            static const Re kStat(R"([A-Za-z]+)");
            const std::string text = stats["Main Stat"].get<std::string>();
            for (std::sregex_iterator i(text.begin(), text.end(), kStat.regex()), end; i != end; ++i) m.mainStats.push_back(i->str());
        }
        m.addedDamageEffectiveness = 1.0;
        nlohmann::json text = levelText(*skill, s.level);
        if (text.empty())   // an Empower Skill with no level table: its card's blocks after the summary
            for (std::size_t i = 1; i < arr(*skill, "description").size(); ++i)
                for (const auto& l : (*skill)["description"][i]) text.push_back(l);
        // tlidb leaves an unfilled "#skillstone, 1894, affix#" in Blazing Incineration's level rows for the lines its card lists last.
        if (std::ranges::any_of(text, [](const auto& l) { return l.is_string() && l.template get<std::string>().starts_with("#skillstone"); }))
            for (const auto& l : arr(*skill, "description").back()) text.push_back(l);
        double count = 1.0, falloff = -1.0, duration = 0.0;
        bool empty = false;   // Blazing Spin below Stage 4: no stacks
        bool repeats = false;   // Thunderlight Arrow: "The Projectiles fired by this skill can hit the same enemy."
        std::vector<Mod> lines;
        for (const auto& l : text) {
            if (!l.is_string()) continue;
            std::string n = normalizeText(l.get<std::string>());
            std::smatch sm;
            if (rxSearch(n, sm, kDeals)) {
                const double pct = std::stod(sm[2].str());
                if (m.baseDamagePct <= 0.0) {
                    if (const auto t = damageTypeMaskFromString(sm[1].str()))
                        for (DamageType d : kAllDamageTypeList)
                            if (*t == bit(d)) m.damageType = d;
                    m.baseDamagePct = pct;
                } else {
                    m.hits += pct / m.baseDamagePct;   // Bleak Grass's Spike Explosion
                    m.rolls += 1.0;
                }
                if (n.find("persistent") != std::string::npos) m.persistent = true;
                continue;
            }
            if (rxMatch(n, sm, kLasts)) {
                duration = std::stod(sm[1].str()) * (empower ? empowerDuration : 1.0);
                continue;
            }
            if (rxSearch(n, sm, kStrikes)) count = std::stod(sm[1].str());
            static const Re kEuphoria(R"(^the next (\d+) use\(s\) of other non-channeled skills deal \+([\d.]+)% additional hit damage while the skill lasts\. -([\d.]+)% to this damage bonus after casting another skill$)");
            if (rxMatch(n, sm, kEuphoria)) {
                m.euphoriaUses = std::stoi(sm[1].str());
                m.euphoriaPct = std::stod(sm[2].str());
                m.euphoriaStep = std::stod(sm[3].str());
                continue;
            }
            if (n.find("can hit the same enemy") != std::string::npos) repeats = true;
            if (rxSearch(n, sm, kFalloff)) falloff = std::stod(sm[1].str());
            if (rxMatch(n, sm, kStage)) {
                if (s.minions.magusStage < std::stoi(sm[1].str())) {
                    empty = n.find("grants a stack of buff") != std::string::npos;   // Blazing Spin's stacks, from the same Stage
                    continue;
                }
                n = sm[2].str();
            }
            if (!empty && magusHitStacks(m, n, duration)) continue;
            static const Re kTriggerAfter(R"(^triggers this skill after casting (\d+) other skills?$)");
            static const Re kCritRecently(R"(^\+?([\d.]+)% additional damage if the skill has dealt a critical strike recently$)");
            if (rxMatch(n, sm, kTriggerAfter)) {
                m.triggerAfterUses = std::stoi(sm[1].str());
                continue;
            }
            if (rxMatch(n, sm, kCritRecently)) {
                m.critRecentlyPct = std::stod(sm[1].str());
                continue;
            }
            if (n == "inflicts frostbite when this skill deals hit cold damage" && s.minions.magusStage >= 2)
                b.externalAilments.push_back("Frostbite");
            if (rxMatch(n, sm, kBaseProjectile)) count += std::stod(sm[1].str());
            if (n.starts_with("each stack of the buff")) continue;
            // Gold Rush: "+6% additional damage for each enemy affected. Stacks up to 10 time(s)": the Elite dummy counts as
            // 5 (owner's clip, 2026-11-04: x1.31 while it is up).
            static const Re kPerAffected(R"(^(?:when this skill deals damage, )?\+?([\d.]+)% additional damage for each enemy (?:affected|in the area of effect)\. stacks up to (\d+) time(?:\(s\)|s)?$)");
            // Withering Payback at Stage 4: "+50% additional Ultimate Damage".
            static const Re kUltimateBuff(R"(^\+?([\d.]+)% additional ultimate damage$)");
            if (rxMatch(n, sm, kUltimateBuff)) {
                for (Mod mod : parseModLine("+" + sm[1].str() + "% additional damage", "Minion skill: " + m.name).mods) {
                    mod.requiredTags |= bit(SkillTag::Ultimate);
                    lines.push_back(std::move(mod));
                }
                continue;
            }
            if (rxMatch(n, sm, kPerAffected)) {
                const double enemies = b.config.varOr("enemy count", b.config.flag("not fighting an elite") ? 1.0 : constants::kEliteEnemyCount);
                n = std::format("+{:g}% additional damage", std::stod(sm[1].str()) * std::min(enemies, std::stod(sm[2].str())));
            }
            if (rxMatch(n, sm, kPerEnemy)) {   // Rock Blast: the dummy counts as 5 (owner, 2026-12-23)
                static const Re kMost(R"(stacks up to (\d+))");
                std::smatch most;
                const double cap = rxSearch(n, most, kMost) ? std::stod(most[1].str()) : constants::kEliteEnemyCount;
                const double enemies = b.config.varOr("enemy count", b.config.flag("not fighting an elite") ? 1.0 : constants::kEliteEnemyCount);
                n = std::format("+{:g}% additional damage", std::stod(sm[1].str()) * std::min(enemies, cap));
            }
            if (n.starts_with("the skill deals ")) n.erase(0, 16);   // Permafrost Cast
            static const Re kLasting(R"( while the skill lasts$)");
            static const Re kThisSkill(R"( for this skill$)");
            n = rxReplace(rxReplace(n, kLasting, ""), kThisSkill, "");
            for (const Mod& mod : parseModLine(n, "Minion skill: " + m.name).mods) {
                // Towering Mountains' "0.2% additional damage for this skill for every +1% Attack Speed" (owner, 2026-11-07): SkillDps
                // counts the Magus' Attack Speed.
                const bool perSpeed = mod.per && mod.per->var == "attack speed";
                const bool perFrostbite = mod.per && mod.per->var == "frostbite rating";
                const bool damage = (mod.stat == "Damage" || mod.stat == "HitDamage") && (!mod.per || perSpeed || perFrostbite) && mod.conditions.empty();
                const bool buff = mod.stat == "CritRating" || mod.stat == "AttackSpeed" || mod.stat == "CastSpeed" ||
                                  mod.stat == "Speed" || mod.stat == "Penetration";
                if (damage || (empower && buff)) lines.push_back(mod);
            }
        }
        if (m.ultimate) {
            // Hits on the dummy (owner, 2026-11-04): Molten Rising's 4 pillars, Towering Mountains 2, Lightning Surge about 8 Chains
            // a cast (his clip, ASSUMED), World of Thorns one number a cast (his clip, ASSUMED), Ice Earthshaker 1.
            if (m.baseDamagePct <= 0.0)   // "Deals 637% of Base Damage as Spell Fire Damage", Lightning Surge's Chains
                for (const auto& row : arr(*skill, "levels"))
                    if (row.value("level", 0) == s.level) m.baseDamagePct = row.value("added_damage_effectiveness", 0.0);
            if (m.tags & bit(SkillTag::Fire)) m.damageType = DamageType::Fire;
            if (m.name == "Molten Rising") m.hits = m.rolls = 4.0;
            if (m.name == "Towering Mountains") m.hits = m.rolls = 2.0;
            if (m.name == "Lightning Surge") m.hits = m.rolls = 8.0;
            magusUltimateSupports(m, canvas);
            count = 1.0;
            falloff = -1.0;
        }
        if (m.enhanced && falloff >= 0.0 && s.minions.magusStage >= 5)
            for (const Mod& mod : b.mods.mods())
                if (mod.stat == "MagusEmpoweredProjectiles" && mod.skillScope == s.name) {
                    const double each = 1.0 - falloff / 100.0;
                    heavyArrow = (1.0 + (count + mod.value - 1.0) * each) / (1.0 + (count - 1.0) * each);
                }
        if (falloff >= 0.0 && count > 1.0) {
            m.hits = 1.0 + (count - 1.0) * (1.0 - falloff / 100.0);
            m.rolls = count;
        } else if (count > 1.0) {
            // Rock Blast: a use lands its strikes twice and takes twice the card's cast time (owner's clip, 2026-11-04: 6
            // hits 0.133 s apart over 0.8 s, never 3 alone).
            m.sharedHits = count;
            m.hits = m.rolls = 2.0 * count;
            m.castSpeed /= 2.0;
        } else if (m.enhanced && !repeats) {
            m.sharedHits = m.hits;
            m.hits *= 2.0;      // Permafrost Cast, Blazing Incineration: a hit at each end of the use; Bleak Grass a spike and its explosion
            m.rolls *= 2.0;
        }
        if (repeats) {          // Thunderlight Arrow: 3 full hits, half a use apart
            m.sharedHits = m.hits;
            m.hits *= m.enhanced ? 3.0 : 1.0;
            m.rolls *= m.enhanced ? 3.0 : 1.0;
        }
        if (m.enhanced && canvas.explosions > 0.0)
            for (double* v : {&m.hits, &m.rolls, &m.sharedHits}) *v *= 1.0 + canvas.explosions;
        for (Mod& mod : lines) {
            if (!empower) {
                m.own.push_back(std::move(mod));
                continue;
            }
            mod.castBuffSeconds = duration;
            m.buffs.push_back(std::move(mod));
        }
        if (empower) {
            if (m.persistent) m.persistentSeconds = duration;
            m.euphoriaSeconds = duration;
            // Harvest Time: "When ... at Stage 3 or higher and Empowered, 15.6% additional damage for them".
            // Clustering Sand: "+50% additional damage while the Empower Skill ... lasts", at any Stage.
            for (Mod mod : b.mods.mods())
                if (mod.skillScope == s.name &&
                    ((mod.stat == "MagusEmpoweredDamage" && s.minions.magusStage >= 3) || mod.stat == "MagusWhileEmpowerDamage")) {
                    mod.stat = "Damage";
                    mod.castBuffSeconds = duration;
                    m.buffs.push_back(std::move(mod));
                }
        }
        m.own.insert(m.own.end(), converts.begin(), converts.end());
        // A buff-only Empower Skill (Thundercloud Surge) deals nothing; its cast still takes its time.
        s.minions.skills.push_back(std::move(m));
    }
    if (heavyArrow > 1.0)   // while Empowered: up for the Empower Skill's share of the time, as Harvest Time's bonus
        for (MainSkill::MinionSkill& m : s.minions.skills)
            if (m.empower && m.euphoriaSeconds > 0.0) {
                Mod mod;
                mod.stat = "HitDamage";
                mod.type = ModType::Additional;
                mod.value = (heavyArrow - 1.0) * 100.0;
                mod.requiredTags = bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus) | bit(SkillTag::EnhancedSkill);
                mod.source = "Heavy Arrow";
                mod.castBuffSeconds = m.euphoriaSeconds;
                m.buffs.push_back(std::move(mod));
            }
    loadMinionSupports(b, data);
}

} // namespace

// Synthetic Troops (owner, 2026-11-03): "+2 to Max Summonable Synthetic Troops" adds to a Synthetic Troop skill's
// "summons up to N", and "The number of Max Synthetic Troops In Map is fixed at 1" holds it at 1. ASSUMED: never
// fewer than 1.
int LoadContext::troops(const nlohmann::json& card, int count) {
    if (!(cardTags(card) & bit(SkillTag::SyntheticTroop))) return count;
    const EvalContext character{0, 0, &b.config, "", nullptr};
    if (b.mods.flag("OneMinionPerTroopSkill", character)) return 1;   // Contained Mind
    if (const double fixed = b.mods.sum(ModType::Base, {"SyntheticTroopsFixed"}, character); fixed > 0.0)
        return static_cast<int>(fixed);
    return std::max(1, count + static_cast<int>(b.mods.sum(ModType::Base, {"MaxSyntheticTroops"}, character)));
}

// Nature's Party: a Thunder Magus that is out Numbs the dummy with its hits. ASSUMED: it always has Nourishment.
void LoadContext::naturesPartyNumbed() {
    const bool out = b.main.name == "Summon Thunder Magus" ||
                     std::ranges::any_of(b.magi.inMap, [](const auto& m) { return m.first == "Summon Thunder Magus" && m.second > 0; });
    if (out && std::ranges::any_of(b.mods.mods(), [](const Mod& m) { return m.stat == "NourishLightning"; }))
        b.externalAilments.push_back("Numbed");
}

// Boss's "Can obtain Bond": Bond is up on the dummy (owner, 2026-11-04).
void LoadContext::bond() {
    // Ocean of Rock and the crafted affix carry the talent's name in front: "[Boss] Can obtain Bond".
    if (std::ranges::any_of(b.lines, [](const auto& l) {
            const std::string line = normalizeText(l.line);
            return line == "can obtain bond" || line == "[boss] can obtain bond";
        }))
        b.config.flags.try_emplace("having bond", true);
    // Bond sits at its cap on the dummy unless the Config supplies a stack count.
    const EvalContext character{0, 0, &b.config, "", nullptr};
    const double cap = 3.0 + b.mods.sum(ModType::Base, {"MaxBondStacks"}, character);
    const bool hasBond = b.config.flag("having bond");
    b.config.vars.try_emplace("stack of bond", hasBond ? cap : 0.0);
    b.config.flags["bond at max"] = hasBond && b.config.varOr("stack of bond", 0.0) >= cap;
}

// Synthetic Troops (owner, 2026-11-03). Command is the build's, from its gains a second (Config "command" sets it).
void LoadContext::syntheticTroops() {
    if (b.config.flag("has synthetic troops")) {
        // "if a Synthetic Troop Skill has been cast recently": in a fight you keep casting it (ASSUMED), as a Sentry Skill.
        b.config.flags.try_emplace("synthetic troop skill cast recently", true);
        // Mechanical Tree's "for every Synthetic Troop": every slotted troop skill's troops, up to the map's max.
        static const Re kUpTo(R"(summons up to (\d+) minions)", Re::NoCase);
        int out = 0;
        for (const std::string& name : b.activeSkills)
            if (const nlohmann::json* card = data.skill(name); card && (cardTags(*card) & bit(SkillTag::SyntheticTroop))) {
                int count = 1;
                std::smatch cm;
                for (const auto& block : arr(*card, "description"))
                    for (const auto& l : block)
                        if (const std::string text = l.is_string() ? l.get<std::string>() : ""; rxSearch(text, cm, kUpTo))
                            count = std::max(count, std::stoi(cm[1].str()));
                out += troops(*card, count);
            }
        b.config.vars.try_emplace("synthetic troops in map", std::min(out, kMaxSyntheticTroopsInMap));
        const EvalContext character{0, 0, &b.config, "", nullptr};
        // Contained Mind: the troops out, one for each troop skill (owner, 2026-11-05), up to the map's max.
        int troopSkills = 0;
        for (const std::string& name : b.activeSkills)
            if (const nlohmann::json* card = data.skill(name); card && (cardTags(*card) & bit(SkillTag::SyntheticTroop))) ++troopSkills;
        int inMap = kMaxSyntheticTroopsInMap;
        if (const double fixed = b.mods.sum(ModType::Base, {"SyntheticTroopsFixed"}, character); fixed > 0.0) inMap = static_cast<int>(fixed);
        b.config.vars.try_emplace("synthetic troop minions", std::min(troopSkills, inMap));
        // Contained Mind: a troop skill that is not the main skill, worked out for Full DPS, by its empty Support slots.
        if (const double perSlot = b.mods.sum(ModType::Base, {"NonMainTroopEmptySlotDamage"}, character);
            perSlot > 0.0 && (b.main.tags & bit(SkillTag::SyntheticTroop)) && !(b.main.tags & bit(SkillTag::Main))) {
            int empty = kSupportSlots;
            for (const auto& s : arr(skills, "active"))
                if (s.is_object() && s.value("name", "") == b.main.name)
                    for (const auto& sup : arr(s, "supports"))
                        if (sup.is_object() && !sup.value("name", "").empty()) --empty;
            if (empty > 0) {
                Mod m;
                m.stat = "Damage";
                m.type = ModType::Additional;
                m.value = perSlot * empty;
                m.requiredTags = bit(SkillTag::Minion) | bit(SkillTag::SyntheticTroop);
                m.source = "Contained Mind: empty Support slots";
                b.mods.add(std::move(m));
            }
        }
        // A support's gain (Maniacal Army) is scoped to its skill, and counts all the same.
        // Gains that need the troops to hit (group "combat") are kept apart for the Dummy, which starts them at the first hit.
        double idleGain = 0.0, combatGain = 0.0, returnScale = 1.0;
        for (const Mod& m : b.mods.mods()) {
            if (m.stat != "CommandPerSecond" && m.stat != "CommandReturnSpeed") continue;
            const EvalContext own{m.requiredTags, 0, &b.config, m.skillScope, nullptr};
            if (!b.mods.applies(m, own)) continue;
            if (m.stat == "CommandReturnSpeed") returnScale += b.mods.effectiveValue(m, own) / 100.0;
            else (m.group == "combat" ? combatGain : idleGain) += b.mods.effectiveValue(m, own);
        }
        returnScale = std::max(0.0, returnScale);
        const double commandCap = 100.0 + b.mods.sum(ModType::Base, {"MaxCommand"}, character);
        const bool commandSet = b.config.vars.contains("command");
        b.config.vars.try_emplace("command", averageCommand(idleGain + combatGain, commandCap, commandBursts, returnScale));
        if (!commandSet && commandCap > 0.0 && (idleGain + combatGain > 0.0 || !commandBursts.empty())) {
            CommandGains g{idleGain, combatGain, commandCap, b.config.varOr("command", 0.0), returnScale, {}, {}};
            for (const CommandBurst& burst : commandBursts) {
                g.bursts.emplace_back(burst.amount, burst.interval);
                g.burstSkills.push_back(burst.skill);
            }
            b.command = std::move(g);
        }
        if ((b.main.tags & bit(SkillTag::SyntheticTroop)) && data.minions.is_object())
            if (const nlohmann::json* card = data.skill(b.main.name)) loadTroops(b, data, *card);
    }
}

// Groundslam (Medium Ember Automaton): "Gains a buff when casting this skill: -25% additional damage dealt by enemies within 10m
// nearby. Lasts for 5 s" protects you as well as your Minions (owner, 2027-01-02), on average over its cooldown. ASSUMED: cast
// whenever ready, its Automatons together (copies never add up), everyone in reach. Charge Calling's troops use no skills.
static void minionGuardBuffs(BuildState& b, const nlohmann::json& minions, const BuildState::Summon& s) {
    static const Re kGuard(R"(^gains a buff when casting this skill: -([\d.]+)% additional damage dealt by enemies within [\d.]+ ?m nearby\. lasts (?:for )?([\d.]+) ?s\.?$)");
    if (b.mods.flag("ChargeCalling", EvalContext{0, 0, &b.config, "", nullptr})) return;
    const nlohmann::json& troops = obj(minions, "troops");
    const nlohmann::json& skills = obj(minions, "skills");
    const auto troop = troops.find(s.name);
    if (troop == troops.end()) return;
    for (const auto& n : arr(*troop, "minion_skills")) {
        const auto card = skills.find(n.get<std::string>());
        if (card == skills.end() || !obj(*card, "stats").contains("Cooldown")) continue;
        for (const auto& block : arr(*card, "description"))
            for (const auto& l : block) {
                std::smatch sm;
                const std::string text = l.is_string() ? normalizeText(l.get<std::string>()) : "";
                if (!rxMatch(text, sm, kGuard)) continue;
                const EvalContext ctx{s.tags | cardTags(*card) | bit(SkillTag::Minion), 0, &b.config, s.name, nullptr};
                double increased = 0.0, more = 1.0;   // the Minions' own Cooldown Recovery Speed, as Troops.cpp
                for (const Mod& m : b.mods.mods()) {
                    if (m.stat != "CooldownRecoverySpeed" || !(m.requiredTags & bit(SkillTag::Minion)) || !b.mods.applies(m, ctx)) continue;
                    if (m.type == ModType::Increased) increased += b.mods.effectiveValue(m, ctx);
                    else if (m.type == ModType::Additional) more *= 1.0 + b.mods.effectiveValue(m, ctx) / 100.0;
                }
                const double cooldown = std::atof((*card)["stats"]["Cooldown"].get<std::string>().c_str()) / std::max(0.01, (1.0 + increased / 100.0) * more);
                Mod guard;
                guard.stat = "IncomingDamage";
                guard.type = ModType::Additional;
                guard.value = -std::stod(sm[1].str()) * std::min(1.0, cooldown > 0.0 ? std::stod(sm[2].str()) / cooldown : 1.0);
                guard.source = "Minion skill: " + n.get<std::string>();
                b.mods.add(guard);
                guard.requiredTags = bit(SkillTag::Minion);
                b.mods.add(std::move(guard));
            }
    }
}

// Each summon skill's Minion stats from tlidb's table, and what damage lines read of them. The nearest troop's Max Life and Energy
// Shield (Spell Tangle, Self-Destruct) are the main skill's troop's, else the first troop skill's; Config "synthetic troop max life"
// and "... max energy shield" set them.
void LoadContext::minionStats() {
    if (!data.minions.is_object()) return;
    std::set<std::string> seen;
    for (const char* list : {"active", "passive"})
        for (const auto& s : arr(skills, list)) {
            const std::string name = s.is_object() ? s.value("name", "") : "";
            const nlohmann::json* card = name.empty() ? nullptr : data.skill(name);
            if (!card || !(cardTags(*card) & bit(SkillTag::Summon)) || (cardTags(*card) & bit(SkillTag::Support))) continue;
            BuildState::Summon out;
            out.magus = (cardTags(*card) & bit(SkillTag::SpiritMagus)) != 0;
            if (!out.magus && !obj(data.minions, "troops").contains(card->value("name", ""))) continue;
            if (!seen.insert(name).second) continue;
            out.name = name;
            out.tags = cardTags(*card);
            out.level = b.skillLevels.contains(name) ? b.skillLevels[name] : kBaseSkillLevel;
            const auto onMap = std::ranges::find(b.magi.inMap, name, &std::pair<std::string, int>::first);
            out.count = !out.magus ? troopCount(b, *card, out.level) : onMap != b.magi.inMap.end() ? onMap->second : 1;
            const nlohmann::json& table = obj(data.minions, out.magus ? "spirit_magus" : "synthetic_troop");
            const nlohmann::json& rows = arr(table, "levels");
            for (const auto& row : rows)
                if (row.value("level", 0) == std::clamp(out.level, 1, static_cast<int>(rows.size()))) {
                    out.life = row.value("hp", 0.0);
                    out.armor = row.value("armour", 0.0);
                }
            out.shield = obj(table, "fixed").value("shield", 0.0);
            out.resistance = obj(table, "fixed").value("Fire Resistance", 0.0);
            if (out.life > 0.0 && out.count > 0) {
                if (!out.magus) minionGuardBuffs(b, data.minions, out);
                b.summons.push_back(std::move(out));
            }
        }
    // Mind Control: Enthrall links to your Minions. ASSUMED: to all of them, within its own limit of 6.
    double linked = 0.0;
    for (const BuildState::Summon& s : b.summons) linked += s.count;
    b.config.vars.try_emplace("minions linked", linked);
    const BuildState::Summon* troop = nullptr;
    for (const BuildState::Summon& s : b.summons)
        if (!s.magus && (!troop || s.name == b.main.name)) troop = &s;
    if (!troop) return;
    // Peril of Synthetic Troops adds a share of your Max Life and Energy Shield: those are worked out only for it.
    const bool peril = std::ranges::any_of(b.mods.mods(), [](const Mod& m) { return m.stat == "PlayerLifeToMinions" || m.stat == "PlayerShieldToMinions"; });
    const Defences yours = peril ? calculateDefences(b) : Defences{};
    for (const MinionDefences& d : minionDefences(b, yours))
        if (d.skill == troop->name) {
            b.config.vars.try_emplace("synthetic troop max life", d.maxLife);
            if (d.maxEnergyShield > 0.0) b.config.vars.try_emplace("synthetic troop max energy shield", d.maxEnergyShield);
        }
}

// The kinds of Spirit Magus summoned (Friend of Spirit Magi's "at least 2 type(s) of Spirit Magus at the same time"): each
// Spirit Magus summon skill slotted, active or passive, is one kind. ASSUMED: each slotted one is summoned. Config sets it.
void LoadContext::spiritMagusTypes() {
    std::set<std::string> kinds;
    for (const char* list : {"active", "passive"})
        for (const auto& s : arr(skills, list)) {
            const nlohmann::json* card = s.is_object() ? data.skill(s.value("name", "")) : nullptr;
            if (card && (cardTags(*card) & bit(SkillTag::SpiritMagus)) && (cardTags(*card) & bit(SkillTag::Summon)))
                kinds.insert(card->value("name", ""));
        }
    if (!kinds.empty()) b.config.vars.try_emplace("spirit magus types", static_cast<double>(kinds.size()));
}

// Spirit Magi in the map (owner, 2026-11-07): one cap across the summon skills; each has the count you chose, else
// all it can summon, in Skill Slot order until the cap is reached.
// Another main skill's build has them out too (Nourishing Spring Rain, Circle of Life, Nature's Party).
void LoadContext::magiOnTheMap() {
    b.magi.cap = magiMapCap(b);
    int used = 0;
    for (const char* kind : {"active", "passive"})
        for (const auto& slot : arr(skills, kind)) {
            const std::string name = slot.is_object() ? slot.value("name", "") : "";
            const nlohmann::json* other = name.empty() ? nullptr : data.skill(name);
            if (!other || !(cardTags(*other) & bit(SkillTag::SpiritMagus)) || !(cardTags(*other) & bit(SkillTag::Summon))) continue;
            if (std::string_view(kind) == "passive" && !slot.value("enabled", true)) continue;
            if (std::ranges::find(b.magi.inMap, name, &std::pair<std::string, int>::first) != b.magi.inMap.end()) continue;
            int n = magusSummonable(b, name);
            if (slot.contains("magi_out") && slot["magi_out"].is_number()) n = std::clamp(slot["magi_out"].get<int>(), 0, n);
            n = std::clamp(n, 0, b.magi.cap - used);
            used += n;
            b.magi.inMap.emplace_back(name, n);
        }
    if (!b.magi.inMap.empty()) b.config.vars.try_emplace("spirit magi", used);
}

// "Origin of Thunder gains an additional effect: ... for you and your Minions" names both already: not a basic Origin effect.
static bool namedOriginLine(const Mod& m) {
    return std::ranges::any_of(m.conditions, [](const Condition& c) {
        return c.flag.starts_with(kOriginFlag) && c.flag != "affected by origin of spirit magus";
    });
}

// Merging Stream (Vigilant Breeze, owner 2026-11-07): the basic Origin effects go to every Spirit Magus and not to Iris, at
// the Magus' Origin Effect (its "for every 2 Growth" line too). The main skill's own card lines ("Skill: ") are not its Origin.
void LoadContext::mergingStream() {
    if (std::ranges::any_of(b.mods.mods(), [](const Mod& m) { return m.stat == "MergingStream"; }))
        for (Mod& m : b.mods.mutableMods())
            if (m.effectStat == "OriginEffect" && !m.source.starts_with("Skill: ") && !namedOriginLine(m)) m.requiredTags |= bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus);

    if (!(b.main.tags & bit(SkillTag::SpiritMagus))) magiOnTheMap();
    if ((b.main.tags & bit(SkillTag::SpiritMagus)) && (b.main.tags & bit(SkillTag::Summon)) && data.minions.is_object())
        if (const nlohmann::json* card = data.skill(b.main.name)) {
            const bool empowerDown = skills.value("magus_empower_down", false);
            const bool growthSet = b.config.var("spirit magus growth").has_value();
            magiOnTheMap();
            // The Magus you are Merged with (owner, 2026-11-07): your choice, else the first in Skill Slot order with one out.
            for (const auto& [name, n] : b.magi.inMap)
                if (n > 0 && (b.magi.merged.empty() || name == skills.value("merged", ""))) b.magi.merged = name;
            // Vigilant's choices (owner, 2026-11-07), on unless switched off: they are read while loading.
            const nlohmann::json& off = arr(cfg, "flags_off");
            if (std::ranges::any_of(b.mods.mods(), [](const Mod& m) { return m.stat == "VigilantBreeze"; }))
                for (const char* f : {"in vigilant", "merged magus uses empower", "merged magus uses ultimate"})
                    if (std::ranges::find(off, nlohmann::json(f)) != off.end()) b.config.flags[f] = false;
                    else b.config.flags.try_emplace(f, true);
            loadMagus(b, data, *card, empowerDown);
            if (!empowerDown && !growthSet && b.magi.empowerUptime < 1.0) {
                nlohmann::json down = build;
                down["skills"] = skills;
                down["skills"]["magus_empower_down"] = true;
                b.magi.empowerDown = std::make_shared<BuildState>(loadBuild(data, down));
            }
            // Growth that comes and goes (owner, 2026-11-07): a state per Stage that Breeze (Vigilant) and Savage Growth's buff reach.
            const EvalContext magusCtx{bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus), 0, &b.config, b.main.name, nullptr};
            const auto magusStat = [&](const char* stat) { return b.mods.sum(ModType::Base, {stat}, magusCtx); };
            auto variant = [&](const char* pass, const std::function<void(nlohmann::json&)>& change) {
                nlohmann::json v = build;
                v["skills"] = skills;
                v["skills"][pass] = true;
                if (!v.contains("config")) v["config"] = nlohmann::json::object();
                change(v["config"]);
                return std::make_shared<BuildState>(loadBuild(data, v));
            };
            if (!empowerDown && !growthSet && !skills.value("growth_pass", false)) {
                double most = magusStat("SavageGrowthUses") > 0.0 ? magusStat("SavageGrowthFrom") : 0.0;
                if (b.magi.vigilant && !b.config.var("breeze stacks"))
                    most += b.magi.growthPerBreeze * (magusStat("BreezeGainCap") + magusStat("WhisperCap") + magusStat("WarmestPerCap") +
                                                      magusStat("BlowingPerCap"));
                else if (b.magi.vigilant) most += b.magi.growthPerBreeze * *b.config.var("breeze stacks");
                auto stage = [&](double extra) {
                    return std::min(5, static_cast<int>(std::clamp(b.magi.growthBase + extra, kBaseMagusGrowth, kMaxMagusGrowth) / 100.0));
                };
                if (most > 0.0 || b.magi.vigilant)
                    for (int e = 0, last = -1; e <= static_cast<int>(std::ceil(most)); ++e)
                        if (const int k = stage(e); k != last) {
                            last = k;
                            b.magi.growthStages.emplace_back(e, variant("growth_pass", [e](nlohmann::json& c) {
                                c["vars"]["extra magus growth"] = e;
                                c["vars"]["breeze stacks"] = 0;   // its Growth is in the extra; SkillDps sets the stacks
                            }));
                        }
            }
            if (b.magi.vigilant && !empowerDown && !skills.value("vigilant_pass", false) && !skills.value("growth_pass", false)) {
                if (magusStat("AllMerged") <= 0.0 && b.main.minions.troops > 1)
                    b.magi.vigilantPlain = variant("vigilant_pass", [](nlohmann::json& c) {
                        if (!c.contains("flags")) c["flags"] = nlohmann::json::array();
                        c["flags"].push_back("magus not merged");
                    });
            }
        }
}

// Debuffs put on the enemy by your own hits (Mod.h kYouHitFlag): always there when the skill worked out is yours. For a summon
// skill's Minions they need another skill of yours that hits (owner, 2026-12-31: "It would require you applying it"). ASSUMED: any
// slotted skill that is on and whose card takes added damage hits the enemy; Config's switch says otherwise. The line of a skill
// or its supports is that skill's, a follower's is its own, and Isomorphic Arms and Comradeship give the Minions the weapon's
// and the belt's.
void LoadContext::ownHits() {
    const bool minions = b.main.minions.troops > 0;
    if (minions) {
        bool hits = false;
        for (const char* kind : {"active", "passive"})
            for (const auto& slot : arr(skills, kind)) {
                const nlohmann::json* card = slot.is_object() && slot.value("enabled", true) ? data.skill(slot.value("name", "")) : nullptr;
                if (!card || (cardTags(*card) & bit(SkillTag::Summon))) continue;
                hits = hits || std::ranges::any_of(arr(*card, "levels"), [](const nlohmann::json& l) {
                    return l.is_object() && l.contains("added_damage_effectiveness");
                });
            }
        b.config.flags.try_emplace(kYouHitFlag, hits);
    }
    const EvalContext character{0, 0, &b.config, "", nullptr};
    std::vector<const std::vector<Mod>*> shared;
    if (minions && b.mods.flag("MinionsGainMainHand", character)) shared.push_back(&b.mainHandMods);
    if (minions && b.mods.flag("MinionsGainBelt", character)) shared.push_back(&b.beltMods);
    auto theirs = [&](const Mod& m) {
        return !m.skillScope.empty() || m.source.starts_with("Follower") || std::ranges::any_of(shared, [&](const std::vector<Mod>* worn) {
            return std::ranges::any_of(*worn, [&](const Mod& w) { return w.stat == m.stat && w.source == m.source; });
        });
    };
    for (Mod& m : b.mods.mutableMods())
        if (!m.conditions.empty() && (!minions || theirs(m)))
            std::erase_if(m.conditions, [](const Condition& c) { return c.flag == kYouHitFlag; });
}

} // namespace tob::load
