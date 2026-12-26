// Netherrealm maps (tob/Netherrealm.h): reads the map lines and works the build out with them.
#include "tob/Netherrealm.h"

#include "DpsOnly.h"
#include "NetherrealmMobs.h"
#include "tob/Build.h"
#include "tob/Constants.h"
#include "tob/Dummy.h"
#include "tob/GameData.h"
#include "tob/ModParser.h"
#include "tob/SkillDps.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <regex>
#include <set>

namespace tob {

namespace {

using Kind = MapLine::Kind;

const auto kFlags = std::regex::icase | std::regex::optimize;

bool has(const std::string& text, const std::regex& pattern) { return std::regex_search(text, pattern); }

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// "energy shield" -> "Energy Shield".
std::string title(const std::string& given) {
    std::string s = lower(given);
    for (std::size_t i = 0; i < s.size(); ++i)
        if (i == 0 || s[i - 1] == ' ') s[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[i])));
    return s;
}

MapLine notCounted(MapLine line, std::string note) {
    line.kind = Kind::NotCounted;
    line.note = std::move(note);
    return line;
}

// The build gets `mod`, if the calculation reads it.
MapLine asMod(MapLine line, const std::string& mod, std::string note = {}) {
    const ParseResult parsed = parseModLine(mod, "Netherrealm");
    if (!parsed.ok || parsed.inert) return notCounted(std::move(line), "The calculation does not have this effect");
    line.kind = Kind::Counted;
    line.lines = {mod};
    line.note = std::move(note);
    return line;
}

// The owner's three maps (game log, 2026-12-25): lines with a trigger or stacks, counted once it has set in. ASSUMED: their
// stacks add up before they multiply.
std::optional<MapLine> triggeredLine(const MapLine& line) {
    static const std::regex kBlock(R"(^([+-][\d.]+)% block chance for you for [\d.]+ ?s when you block)", kFlags);
    static const std::regex kShield(R"(^upon receiving damage beyond [\d.]+% max energy shield recently, you have ([+-][\d.]+)% additional max energy shield\. \(can be triggered up to (\d+) times?)", kFlags);
    static const std::regex kRegain(R"(increase the target's energy shield and life regain by ([+-][\d.]+)% for [\d.]+ ?s, up to (\d+) stacks?)", kFlags);
    static const std::regex kArmor(R"(^([+-][\d.]+)% additional player (armor|evasion|max life|max energy shield)\.?$)", kFlags);
    static const std::regex kLowShield(R"(^upon entering the low energy shield status(?: for the first time)?, the player ([+-][\d.]+)% additional max energy shield\.?$)", kFlags);
    std::smatch m;
    if (std::regex_search(line.text, m, kLowShield))
        return asMod(line, m[1].str() + "% additional Max Energy Shield", "After you fall to Low Energy Shield");
    if (std::regex_search(line.text, m, kBlock))
        return asMod(line, m[1].str() + "% Attack and Spell Block Chance", "After you block");
    if (std::regex_search(line.text, m, kShield))
        return asMod(line, std::format("{:+g}% additional Max Energy Shield", std::stod(m[1]) * std::stod(m[2])), "Triggered " + m[2].str() + " times");
    if (std::regex_search(line.text, m, kRegain))
        return asMod(line, std::format("{:+g}% Life Regain and Energy Shield Regain", std::stod(m[1]) * std::stod(m[2])),
                     "At " + m[2].str() + " stacks, near Magic or Rare monsters");
    if (std::regex_search(line.text, m, kArmor)) return asMod(line, m[1].str() + "% additional " + m[2].str());
    return std::nullopt;
}

// Lines about Low or Full Life, Mana or Energy Shield go by the build's natural state (owner, 2026-12-25): what its seals
// leave, or its Config (LoadContext::lifeAndManaStates). "Upon leaving the Full Life status" counts, all the time, on a
// build that is never at Full Life (10% of its Life sealed, or at Low Life), and not on one with no Life sealed (owner, the
// same day).
std::optional<MapLine> stateLine(const MapLine& line) {
    static const std::regex kLeaving(R"(^upon leaving the full (life|mana|energy shield) status, you (deal|take|receive) ([+-][\d.]+)% additional ((?:[a-z]+ )*)damage\b)", kFlags);
    static const std::regex kAt(R"(^(?:when )?at (low|full) (life|mana|energy shield), you (deal|take|receive) ([+-][\d.]+)% additional ((?:[a-z]+ )*)damage\.?$)", kFlags);
    auto during = [&](const std::string& amount, const std::string& type, bool taken, const std::string& state) {
        return asMod(line, amount + "% additional " + type + (taken ? "damage taken" : "damage") + " when at " + state,
                     "Only on a build that is at " + state + " by itself, from what it seals");
    };
    static const std::regex kEntering(R"(^upon entering the low (life|mana) status, you (deal|take|receive) ([+-][\d.]+)% additional ((?:[a-z]+ )*)damage\b)", kFlags);
    static const std::regex kWhenAt(R"(^the player ([+-][\d.]+)% additional ((?:[a-z]+ )*)damage( taken)? when at (low|full) (life|mana|energy shield)\.?$)", kFlags);
    static const std::regex kTakesAt(R"(^the player takes ([+-]?[\d.]+)% additional ((?:[a-z]+ )*)damage when at (low|full) (life|mana|energy shield)\.?$)", kFlags);
    std::smatch m;
    if (std::regex_search(line.text, m, kTakesAt)) return during(std::format("{:+g}", std::stod(m[1])), m[2], true, title(m[3]) + " " + title(m[4]));
    // One always at Low Life has entered it for good.
    if (std::regex_search(line.text, m, kEntering)) return during(m[3], m[4], lower(m[2]) != "deal", "Low " + title(m[1]));
    if (std::regex_search(line.text, m, kWhenAt)) return during(m[1], m[2], m[3].matched, title(m[4]) + " " + title(m[5]));
    if (std::regex_search(line.text, m, kLeaving))
        return asMod(line, m[3].str() + "% additional " + m[4].str() + (lower(m[2]) != "deal" ? "damage taken" : "damage") +
                               " when not at Full " + title(m[1]),
                     "Only on a build that is never at Full " + title(m[1]) + ", from what it seals");
    if (std::regex_search(line.text, m, kAt)) return during(m[4], m[5], lower(m[3]) != "deal", title(m[1]) + " " + title(m[2]));
    return std::nullopt;
}

// "you deal -9% additional damage every 3 s. Stacks up to 3 times.", "-2% additional damage dealt by you. Stacks up to 30
// time(s)": at full stacks. ASSUMED: the stacks add up before they multiply.
std::optional<MapLine> stackingLine(const MapLine& line) {
    static const std::regex kEvery(R"(^(?:at (low|full) (life|mana|energy shield), )?you deal ([+-]?[\d.]+)% additional ((?:[a-z]+ )*)damage every [\d.]+ ?s\. stacks up to (\d+) times?)", kFlags);
    static const std::regex kDealt(R"(([+-][\d.]+)% additional damage dealt by you\. stacks up to (\d+) time)", kFlags);
    std::smatch m;
    if (std::regex_search(line.text, m, kEvery)) {
        const double total = std::stod(m[3]) * std::stod(m[5]);
        const std::string state = m[1].matched ? title(m[1]) + " " + title(m[2]) : "";
        return asMod(line, std::format("{:+g}% additional {}damage{}", total, m[4].str(), state.empty() ? "" : " when at " + state),
                     "At " + m[5].str() + " stacks" + (state.empty() ? "" : ", only on a build that is at " + state + " by itself, from what it seals"));
    }
    // Beside any other damage line, and for minions as well: a factor on all of it.
    static const std::regex kDefeated(R"(^you and your minions deal (-[\d.]+)% additional damage when an elite is defeated\..*\bstacks up to (\d+) times?)", kFlags);
    if (std::regex_search(line.text, m, kDefeated)) {
        MapLine read = line;
        read.kind = Kind::Counted;
        read.damageFactor = std::max(0.0, 1.0 + std::stod(m[1]) * std::stod(m[2]) / 100.0);
        read.note = "At " + m[2].str() + " stacks, after that many Elites defeated";
        return read;
    }
    // tlidb: Vengeful Spirit is "+5% additional damage taken"; the line gives the stacks (owner's screenshot, 2026-12-25).
    static const std::regex kSpirit(R"(^inflicts a stack of vengeful spirit on you when an elite is defeated\b.*\bup to (\d+) stacks?)", kFlags);
    if (std::regex_search(line.text, m, kSpirit))
        return asMod(line, std::format("{:+g}% additional damage taken", 5.0 * std::stod(m[1])), "At " + m[1].str() + " stacks, after that many Elites defeated");
    if (std::regex_search(line.text, m, kDealt))
        return asMod(line, std::format("{:+g}% additional damage", std::stod(m[1]) * std::stod(m[2])), "At " + m[2].str() + " stacks");
    return std::nullopt;
}

// Wordings with one plain meaning for the build. They were checked against Torchcodex's old list of map affixes (season 7, 2025;
// owner, 2026-12-25: a checklist only, so no line of it is kept here and the numbers are always the player's own log's).
// ASSUMED, as for the lines above: one that a hit sets off is always up, and stacks add up before they multiply.
std::optional<MapLine> plainLine(const MapLine& line) {
    struct Wording {
        std::regex pattern;     // 1: the number; 2: how many stacks, if any
        std::string before;     // the build's line: the number (times the stacks) + `before`
        std::string note;
    };
    static const std::string kHit = "While monsters are hitting you", kRare = "Near Rare monsters";
    auto wording = [](const char* pattern, const char* mod, const std::string& note) { return Wording{std::regex(pattern, kFlags), mod, note}; };
    static const std::vector<Wording> kWordings = {
        wording(R"(^([+-][\d.]+)% additional player damage\.?$)", "% additional damage", ""),
        wording(R"(^the player ([+-][\d.]+)% additional aura effect\.?$)", "% additional Aura Effect", ""),
        wording(R"(^([+-][\d.]+)% additional curse effect against monsters\.?$)", "% additional Curse Effect", ""),
        wording(R"(^([+-][\d.]+)% additional life regain and energy shield regain interval for you\.?$)", "% additional Regain Interval", ""),
        wording(R"(^([+-][\d.]+)% fervor effect\.?$)", "% Fervor effect", ""),
        wording(R"(^([+-][\d.]+)% elemental resistance within [\d.]+ ?s when you receive damage\.?(?: stacks up to (\d+) times?\.?)?$)", "% Elemental Resistance", kHit),
        wording(R"(^([+-][\d.]+)% erosion resistance within [\d.]+ ?s when you receive damage\.?(?: stacks up to (\d+) times?\.?)?$)", "% Erosion Resistance", kHit),
        wording(R"(^([+-][\d.]+)% additional armor within [\d.]+ ?s when you receive damage\.?$)", "% additional Armor", kHit),
        wording(R"(^([+-][\d.]+)% additional evasion for you for [\d.]+ ?s when you are hit\.?$)", "% additional Evasion", kHit),
        wording(R"(^([+-][\d.]+)% block ratio for you for [\d.]+ ?s when you block\.?$)", "% Block Ratio", "After you block"),
        wording(R"(^([+-][\d.]+)% additional monster damage\.?$)", "% additional damage taken", ""),
        wording(R"(^rare monsters make the target take ([+-][\d.]+)% additional damage for [\d.]+ ?s\.(?: stacks up to (\d+) times?\.?)?$)", "% additional damage taken", kRare),
        wording(R"(^when rare monsters hit a target, they reduce the target's armor by ([+-][\d.]+)% for [\d.]+ ?s\.?$)", "% additional Armor", kHit),
        wording(R"(^when (?:magic and )?rare monsters hit a target, they additionally increase the target's life regain by ([+-][\d.]+)% for [\d.]+ ?s(?:, up to (\d+) stacks?)?\.?$)", "% Life Regain", kHit),
        wording(R"(^when (?:magic and )?rare monsters deal damage to a target, they additionally increase the target's energy shield and life regain interval by ([+-][\d.]+)% for [\d.]+ ?s\.?$)",
                "% additional Regain Interval", kHit),
        wording(R"(^when magic monsters deal damage to a target, (?:they|the target) additionally (?:increase the target's life regeneration speed by )?([+-][\d.]+)%(?: life regeneration speed)? for [\d.]+ ?s\.?$)",
                "% additional Life Regeneration Speed", "Near Magic monsters"),
        wording(R"(^player ([+-][\d.]+)% additional energy shield charge speed\.?$)", "% additional Energy Shield Charge Speed", ""),
        wording(R"(^when rare monsters hit a target, they additionally increase the target's energy shield charge speed by ([+-][\d.]+)% for [\d.]+ ?s\.?$)",
                "% additional Energy Shield Charge Speed", kHit),
        wording(R"(^when magic monsters deal damage to a target, the target additionally ([+-][\d.]+)% energy shield charge speed for [\d.]+ ?s\.?$)",
                "% additional Energy Shield Charge Speed", "Near Magic monsters"),
    };
    std::smatch m;
    for (const Wording& w : kWordings) {
        if (!std::regex_search(line.text, m, w.pattern)) continue;
        const bool stacks = m.size() > 2 && m[2].matched;
        const double total = std::stod(m[1]) * (stacks ? std::stod(m[2]) : 1.0);
        std::string note = w.note;
        if (stacks) note = "At " + m[2].str() + " stacks" + (note.empty() ? "" : ", " + lower(note.substr(0, 1)) + note.substr(1));
        return asMod(line, std::format("{:+g}{}", total, w.before), note);
    }
    return std::nullopt;
}

// Lines that put an ailment on you: always up while clearing, and nothing on a build that is immune (owner, 2026-12-25).
// "When Magic and Rare monsters are defeated, there is a 30% chance to inflict Frosted on you", the same with Numbed; "Gets
// Weakened for 8 s if you have moved more than 17 m recently"; "You will be Blinded for 8 s when you have lost 20% of Life"
// (ASSUMED: you are being hit); "+50% chance for Magic and Rare monsters to inflict Blind and Paralysis for 4 s on hit".
// tlidb: Frosted, a Frostbite, 20% less Attack, Cast and Movement Speed (ASSUMED as an additional -20%; Frozen for 2 s at 5
// stacks is not counted); Numbed +5% Lightning Damage taken a stack, up to 10, here always at 10 (owner), times the line's
// own Numbed Effect; Weaken 10% less damage; Paralysis 15% more damage taken. Blind: 20% of your damage misses, all of it
// and not only attacks (the game's hover, owner). Crowd control: Frostbite, Weaken, Blinding, Paralysis and Slow (tlidb).
// Scorch, an Ignite, 20% off every resistance and 30% in Deep Space (its burning is not counted: no source for its size);
// Slow 6% less Attack, Cast and Movement Speed a stack, at most 5 (ASSUMED: the stacks add up, at the line's most).
// Deep Space's "You are constantly ..." lines (another player's logs, shared with the owner, 2026-12-25) are the same ones.
// "+120% additional crowd control effects received" scales every crowd control effect on you, other lines' too (owner,
// 2026-12-25; applyControl).
constexpr const char* kScorched = "-20% Elemental and Erosion Resistance";
constexpr const char* kScorchedDeepSpace = "-30% Elemental and Erosion Resistance";
constexpr int kDeepSpaceLevel = 90;   // its monsters' (tlidb); Profound TM8's are 89

// `lines` from what is left of the ailments.
void linesOf(MapLine& line) {
    line.lines.clear();
    for (const MapLine::Ailment& a : line.ailments) {
        line.lines.insert(line.lines.end(), a.lines.begin(), a.lines.end());
        line.lines.insert(line.lines.end(), a.extra.begin(), a.extra.end());
    }
}

std::optional<MapLine> ailmentLine(MapLine line) {
    static const std::regex kFrosted(R"(\bchance to inflict frosted on you\b)", kFlags);
    static const std::regex kNumbed(R"(\bchance to inflict numbed on you\b(?:.*?([+-][\d.]+)% additional numbed effect for you)?)", kFlags);
    static const std::regex kWeakened(R"(\b(?:gets|be) weakened for [\d.]+ ?s if you have moved more than\b|^you are constantly weakened\.(?: ([+-][\d.]+)% additional crowd control effects received\.?)?$)", kFlags);
    static const std::regex kBlinded(R"(\b(?:gets|be) blinded for [\d.]+ ?s when you have lost\b|^you are constantly blinded\.?$)", kFlags);
    static const std::regex kMaxSlow(R"(^you are constantly slowed and (?:always has max slow stacks\.?$|gain \d+ additional stacks? every [\d.]+ ?s\.(?: the slow effect gains an additional effect: ([+-][\d.]+)% additional movement speed for every stack\.?)?$))", kFlags);
    static const std::regex kBlindParalysis(R"(\bmonsters to inflict blind and paralysis for [\d.]+ ?s on hit\b)", kFlags);
    static const std::regex kScorch(R"(\bchance to inflict scorch on you\b)", kFlags);
    static const std::regex kSlow(R"(\binflict a stack of slow effect on targets\b.*\bstacks up to (\d+) times?)", kFlags);
    static const std::regex kParalysed(R"(^you are constantly paraly[sz]ed\.(?: ([+-][\d.]+)% additional crowd control effects received\.?)?(?: the paralysis effect gains an additional effect: ([+-][\d.]+)% additional ((?:[a-z]+ )*)damage taken\.?)?$)", kFlags);
    constexpr double kNumbedAtMax = 5.0 * 10.0, kSlowPerStack = -6.0, kSlowStacks = 5.0;
    const std::vector<std::string> noSlow = {"ImmuneToSlow", "ImmuneToParalysisAndSlow", "ImmuneToCrowdControl"};
    auto received = [](const std::ssub_match& more) { return more.matched ? std::max(0.0, 1.0 + std::stod(more) / 100.0) : 1.0; };
    const MapLine::Ailment blind{{"-20% additional damage"}, {"ImmuneToBlinding", "ImmuneToBlindingAndWeaken", "ImmuneToCrowdControl"}, "Blinded"};
    MapLine::Ailment paralysis{{"+15% additional damage taken"}, {"ImmuneToParalysis", "ImmuneToParalysisAndSlow", "ImmuneToCrowdControl"}, "Paralysed", 15.0};
    std::smatch m;
    if (has(line.text, kFrosted)) {
        line.ailments = {{{"-20% additional Attack and Cast Speed", "-20% additional Movement Speed"},
                          {"ImmuneToFrostbite", "ImmuneToElementalAilments", "ImmuneToCrowdControl"}, "Frosted", 20.0}};
        line.note = "Always Frosted: 20% less Attack, Cast and Movement Speed. Being Frozen is not counted";
    } else if (std::regex_search(line.text, m, kNumbed)) {
        const double effect = m[1].matched ? std::max(0.0, 1.0 + std::stod(m[1]) / 100.0) : 1.0;
        const std::string percent = std::format("{:+g}%", kNumbedAtMax * effect);
        line.ailments = {{{percent + " additional Lightning damage taken"}, {"ImmuneToNumbed", "ImmuneToElementalAilments"}, "Numbed", kNumbedAtMax * effect}};
        line.note = "Always Numbed at 10 stacks: " + percent + " additional Lightning Damage taken";
    } else if (std::regex_search(line.text, m, kWeakened)) {
        line.controlReceived = received(m[1]);
        const double less = 10.0 * line.controlReceived;
        line.ailments = {{{std::format("{:+g}% additional damage", -less)}, {"ImmuneToWeaken", "ImmuneToBlindingAndWeaken", "ImmuneToCrowdControl"}, "Weakened", less}};
        line.note = std::format("Always Weakened: {:g}% less damage", less);
    } else if (has(line.text, kBlinded)) {
        line.ailments = {blind};
        line.note = "Always Blinded: 20% of your damage misses";
    } else if (has(line.text, kBlindParalysis)) {
        line.ailments = {blind, paralysis};
        line.note = "Always Blinded and Paralysed: 20% of your damage misses, and you take 15% more";
    } else if (std::regex_search(line.text, m, kParalysed)) {
        line.controlReceived = received(m[1]);
        paralysis.strength = 15.0 * line.controlReceived;
        paralysis.lines = {std::format("{:+g}% additional damage taken", paralysis.strength)};
        line.note = std::format("Always Paralysed: you take {:g}% more damage", paralysis.strength);
        if (m[2].matched) {
            paralysis.extra = {m[2].str() + "% additional " + m[3].str() + "damage taken"};
            line.note += ", and " + m[2].str() + "% additional " + m[3].str() + "Damage";
        }
        line.ailments = {paralysis};
    } else if (has(line.text, kScorch)) {
        line.ailments = {{{kScorched}, {"ImmuneToIgnite", "ImmuneToElementalAilments"}, "Scorched", 20.0}};
        line.note = "Always Scorched: 20% off all your resistances, 30% in Deep Space. Its burning is not counted";
    } else if (const bool most = std::regex_search(line.text, m, kMaxSlow); most || std::regex_search(line.text, m, kSlow)) {
        const double stacks = most ? kSlowStacks : std::min(kSlowStacks, std::stod(m[1]));
        const std::string percent = std::format("{:+g}%", kSlowPerStack * stacks);
        line.ailments = {{{percent + " additional Attack and Cast Speed", percent + " additional Movement Speed"}, noSlow, "Slowed", stacks}};
        line.note = std::format("Always Slowed at {:g} stacks: ", stacks) + percent + " Attack, Cast and Movement Speed";
        if (most && m[1].matched) {
            line.ailments[0].extra = {std::format("{:+g}% additional Movement Speed", std::stod(m[1]) * stacks)};
            line.note += std::format(", and {:+g}% Movement Speed", std::stod(m[1]) * stacks);
        }
    } else {
        return std::nullopt;
    }
    for (MapLine::Ailment& a : line.ailments) a.control = a.state != "Numbed" && a.state != "Scorched";
    linesOf(line);
    line.kind = Kind::Counted;
    return line;
}

// Curses on you: "You are constantly Cursed by Lv. 21 Timid and Entangled Pain and receive +80% additional Curse Effect",
// "... Curses inflicted on you gain an additional effect: -20% Defense", and those Magic or Rare monsters put on you, always up
// as their ailments are (owner, 2026-12-25). The curses' own numbers are tlidb's by level. The additional effect counts once for
// each Curse (owner, the same day). ASSUMED: the Curse Effect is for the line's own Curses, and the same Curse from two lines
// counts once, the stronger.
std::optional<MapLine> curseLine(MapLine line) {
    static const std::regex kConstant(R"(^you are constantly cursed by lv\. (\d+) ([a-z ]+?) and ([a-z ]+?)(?: and receive ([+-][\d.]+)% additional curse effect)?\.?(?: curses inflicted on you gain an additional effect: ([+-][\d.]+% [a-z ]+)\.?)?$)", kFlags);
    static const std::regex kInflict(R"(^(?:magic|(?:magic and )?rare) monsters inflict lv\. (\d+) ([a-z ]+?) and ([a-z ]+?) curses? on (?:hit|targets within [\d.]+ ?m)\.?$)", kFlags);
    static const std::array<std::pair<const char*, const char*>, 7> kTaken = {{{"timid", "Hit Damage"}, {"entangled pain", "Damage Over Time"},
        {"vulnerability", "Physical Damage"}, {"scorch", "Fire Damage"}, {"biting cold", "Cold Damage"}, {"electrocute", "Lightning Damage"}, {"corruption", "Erosion Damage"}}};
    std::smatch m;
    const bool constant = std::regex_search(line.text, m, kConstant);
    if (!constant && !std::regex_search(line.text, m, kInflict)) return std::nullopt;
    const double level = std::stod(m[1]);
    double percent = level <= 21.0 ? 19.0 + level : 40.0 + 0.5 * (level - 21.0);
    if (constant && m[4].matched) percent *= std::max(0.0, 1.0 + std::stod(m[4]) / 100.0);
    std::string says;
    for (const int at : {2, 3}) {
        const auto taken = std::ranges::find(kTaken, lower(m[at]), [](const auto& t) { return std::string(t.first); });
        if (taken == kTaken.end()) return notCounted(line, "The calculation does not have this effect");
        const std::string what = std::format("{:+g}% additional ", percent) + taken->second;
        MapLine::Ailment curse{{what + " taken"}, {"ImmuneToCurses"}, title(m[at]), percent, {}, true};
        if (constant && m[5].matched) curse.extra = {m[5].str()};
        line.ailments.push_back(std::move(curse));
        says += (says.empty() ? "" : " and ") + what;
    }
    line.note = "Always Cursed: " + says + " taken";
    if (constant && m[5].matched) line.note += ", and " + m[5].str() + " for each";
    linesOf(line);
    line.kind = Kind::Counted;
    return line;
}

// "Deal -17% additional damage for each Curse effect you have received", "Upon receiving a Curse effect, you deal -12% additional
// damage every 2 s. Stacks up to 3 times.": by the Curses the map's other lines keep on you.
std::optional<MapLine> whileCursedLine(const MapLine& line) {
    static const std::regex kEach(R"(^deal ([+-][\d.]+)% additional damage for each curse effect you have received\.?$)", kFlags);
    static const std::regex kUpon(R"(^upon receiving a curse effect, you deal ([+-][\d.]+)% additional damage every [\d.]+ ?s\. stacks up to (\d+) times?\.?$)", kFlags);
    std::smatch m;
    MapLine read;
    if (std::regex_search(line.text, m, kEach)) {
        read = asMod(line, m[1].str() + "% additional damage");
        read.perCurse = std::stod(m[1]);
    } else if (std::regex_search(line.text, m, kUpon)) {
        read = asMod(line, std::format("{:+g}% additional damage", std::stod(m[1]) * std::stod(m[2])));
    } else {
        return std::nullopt;
    }
    read.needs = "Cursed";
    return read;
}

// "Upon being Blinded, you gain -46% additional Attack and Cast Speed", "Upon receiving Paralysis, you deal -46% additional
// damage": what follows from an ailment, so only on a map that has another line keeping you so, and not on a build immune to it.
std::optional<MapLine> afterAilmentLine(const MapLine& line) {
    static const std::regex kUpon(R"(^upon (?:being|receiving) (blinded|blind|paraly[sz]ed|paralysis), you (?:gain|deal) ([+-][\d.]+% additional (?:damage|attack and cast speed))\.?$)", kFlags);
    std::smatch m;
    if (!std::regex_search(line.text, m, kUpon)) return std::nullopt;
    MapLine read = asMod(line, m[2].str());
    read.needs = lower(m[1]).starts_with("blind") ? "Blinded" : "Paralysed";
    return read;
}

// "-20% additional damage", 2.8 times as strong: "-56% additional damage". Nothing takes more than all of it.
std::string scaledLine(const std::string& mod, double factor) {
    const std::size_t end = mod.find('%');
    return std::format("{:+g}", std::max(-100.0, std::stod(mod.substr(0, end)) * factor)) + mod.substr(end);
}

// Takes out the ailments a build is immune to, conditions included ("Immune to Frostbite when ..."), and weakens them by
// "-36% Ignite Effect received" (Scorch) and the like (owner, 2026-12-25).
void applyImmunities(const GameData& data, const nlohmann::json& build, std::vector<MapReport::Row>& rows) {
    if (std::ranges::all_of(rows, [](const MapReport::Row& row) { return row.line.ailments.empty(); })) return;
    const BuildState state = loadBuild(data, build);
    const EvalContext character{0, 0, &state.config, "", nullptr};
    static constexpr std::pair<std::string_view, const char*> kReceived[] = {{"Scorched", "Ignite"}, {"Numbed", "Numbed"}, {"Frosted", "Frostbite"},
        {"Weakened", "Weaken"}, {"Blinded", "Blinding"}, {"Paralysed", "Paralysis"}, {"Slowed", "Slow"}};
    const Defences yours = calculateDefences(state);
    auto received = [&](const MapLine::Ailment& a) {
        const auto at = std::ranges::find(kReceived, a.state, &std::pair<std::string_view, const char*>::first);
        return a.curse || at == std::end(kReceived) ? 1.0 : yours.received(at->second);
    };
    for (MapReport::Row& row : rows) {
        if (row.line.ailments.empty()) continue;
        const std::size_t stopped = std::erase_if(row.line.ailments, [&](const MapLine::Ailment& a) {
            if (received(a) <= 0.0) return true;
            return std::ranges::any_of(a.immunities, [&](const std::string& stat) { return state.mods.flag(stat, character); });
        });
        for (MapLine::Ailment& a : row.line.ailments) {
            const double factor = received(a);
            if (factor == 1.0) continue;
            for (std::string& mod : a.lines) mod = scaledLine(mod, factor);
            for (std::string& mod : a.extra) mod = scaledLine(mod, factor);
            a.strength *= factor;
            row.line.note += std::format(". Your own lines make it {:g} times as strong", factor);
        }
        linesOf(row.line);
        if (row.line.ailments.empty()) row.line.note = "This build is immune to it";
        else if (stopped > 0) row.line.note += ". This build is immune to one of the two";
    }
}

// "+120% additional crowd control effects received" reaches the effects of every line (owner, 2026-12-25); its own line has it
// already. It stays on a build immune to what its own line puts on you. ASSUMED: two such lines multiply, and what an effect
// gains besides ("The Slow Effect gains an additional effect: ...") grows with it.
void applyControl(std::vector<MapReport::Row>& rows) {
    for (MapReport::Row& row : rows) {
        double factor = 1.0;
        for (const MapReport::Row& other : rows)
            if (&other != &row) factor *= other.line.controlReceived;
        bool grown = false;
        for (MapLine::Ailment& a : row.line.ailments) {
            if (!a.control || factor == 1.0) continue;
            for (std::string& mod : a.lines) mod = scaledLine(mod, factor);
            for (std::string& mod : a.extra) mod = scaledLine(mod, factor);
            a.strength *= factor;
            grown = true;
        }
        if (!grown) continue;
        linesOf(row.line);
        row.line.note += std::format(". Another affix here makes it {:g} times as strong", factor);
    }
}

// Lines for the damage your main skill deals (MapLine::damageKind).
void applyDamageKind(const GameData& data, const nlohmann::json& build, std::vector<MapReport::Row>& rows) {
    if (std::ranges::all_of(rows, [](const MapReport::Row& row) { return row.line.damageKind.empty(); })) return;
    const BuildState state = loadBuild(data, build);
    for (MapReport::Row& row : rows)
        if (!row.line.damageKind.empty() && !(state.main.tags & bit(row.line.damageKind == "Attack" ? SkillTag::Attack : SkillTag::Spell))) row.line.lines.clear();
}

// The same ailment or Curse from several lines is on you once, at its strongest (the first of equals).
void applyStrongest(std::vector<MapReport::Row>& rows) {
    std::map<std::string, const MapLine::Ailment*> strongest;
    for (const MapReport::Row& row : rows)
        for (const MapLine::Ailment& a : row.line.ailments)
            if (const MapLine::Ailment*& best = strongest[a.state]; !best || a.strength > best->strength + 1e-9) best = &a;
    for (MapReport::Row& row : rows) {
        std::string already;
        for (MapLine::Ailment& a : row.line.ailments) {
            if (strongest[a.state] == &a) continue;
            a.lines.clear();
            already += (already.empty() ? "" : " and ") + (a.curse ? "Cursed by " : std::string()) + a.state;
        }
        if (already.empty()) continue;
        linesOf(row.line);
        row.line.note += ". Another affix here already keeps you " + already;
    }
}

// Lines that need an ailment (MapLine::needs), once the immunities are taken out.
void applyNeeds(std::vector<MapReport::Row>& rows) {
    std::set<std::string> curses;
    for (const MapReport::Row& row : rows)
        for (const MapLine::Ailment& a : row.line.ailments)
            if (a.curse) curses.insert(a.state);
    for (MapReport::Row& row : rows) {
        const std::string& needs = row.line.needs;
        if (needs.empty()) continue;
        if (needs == "Cursed" && !curses.empty()) {
            const auto count = static_cast<double>(curses.size());
            if (row.line.perCurse != 0.0) row.line.lines = {std::format("{:+g}% additional damage", row.line.perCurse * count)};
            row.line.note = "Another affix keeps you Cursed" + (row.line.perCurse != 0.0 ? std::format(", by {:g} Curses", count) : std::string());
            continue;
        }
        const bool met = std::ranges::any_of(rows, [&](const MapReport::Row& r) {
            return std::ranges::any_of(r.line.ailments, [&](const MapLine::Ailment& a) { return a.state == needs; });
        });
        if (!met) row.line.lines.clear();
        row.line.note = met ? "Another affix keeps you " + needs : "Only while " + needs + ", and no affix here keeps this build so";
    }
}

// Lines about the monsters: the damage they take and deal, their Life, what they put on you.
std::optional<MapLine> monsterLine(MapLine line, const std::string& text) {
    static const std::regex kTake(R"(^monsters take ([+-][\d.]+)% additional damage\.?$)", kFlags);
    static const std::regex kLife(R"(^(?:monsters in the stage )?([+-][\d.]+)% additional (?:max|monster) life\.?$)", kFlags);
    static const std::regex kDeal(R"(^monsters (?:in the stage )?(?:deal )?([+-][\d.]+)% additional ((?:[a-z]+ )*)damage\.?$)", kFlags);
    static const std::regex kDealFor(R"(^([+-][\d.]+)% additional ((?:[a-z]+ )*)damage for monsters\.?$)", kFlags);
    static const std::regex kPenetration(R"(^\+?([\d.]+)% (fire|cold|lightning|erosion|elemental) resistance penetration for ((?:magic and )?rare )?monsters\.?$)", kFlags);
    static const std::regex kResistance(R"(^[+-][\d.]+% monster (?:fire|cold|lightning|erosion|elemental) resistance\.?$)", kFlags);
    static const std::regex kAffliction(R"(^rare monsters inflict [\d.]+ affliction inflicted per second\.?$)", kFlags);
    std::smatch m;
    static const std::regex kTakenBy(R"(^([+-][\d.]+)% additional damage taken by monsters\.?$)", kFlags);
    // "Elites take -65% additional damage upon taking damage. Lasts for 1s. Stacks up to 1 time" (ASSUMED: always up).
    static const std::regex kElites(R"(^elites take ([+-][\d.]+)% additional damage upon taking damage\. lasts for [\d.]+ ?s\. stacks up to (\d+) times?\.?$)", kFlags);
    const bool elites = std::regex_search(text, m, kElites);
    if (elites || std::regex_search(text, m, kTake) || std::regex_search(text, m, kTakenBy)) {
        line.kind = Kind::Counted;
        line.damageFactor = std::max(0.0, 1.0 + std::stod(m[1]) * (elites ? std::stod(m[2]) : 1.0) / 100.0);
        if (elites) line.note = "While you keep hitting them";
        return line;
    }
    if (std::regex_search(text, m, kLife)) {
        line.kind = Kind::Counted;
        line.lifeFactor = std::max(0.0, 1.0 + std::stod(m[1]) / 100.0);
        line.note = "Longer kills, the same DPS";
        return line;
    }
    if (std::regex_search(text, m, kDeal)) return asMod(line, m[1].str() + "% additional " + m[2].str() + "damage taken");
    if (std::regex_search(text, m, kDealFor)) return asMod(line, m[1].str() + "% additional " + m[2].str() + "damage taken");
    if (std::regex_search(text, m, kPenetration))
        return asMod(line, "+" + m[1].str() + "% monster " + m[2].str() + " resistance penetration", m[3].matched ? "Against Rare monsters" : "");
    // "-35% additional damage taken for Rare monsters affected by control effects": on a build that puts one on the enemy
    // (owner, 2026-12-25: every monster is taken as Rare, as for Affliction).
    static const std::regex kControlled(R"(^([+-][\d.]+)% additional damage taken for rare monsters affected by (?:crowd )?control effects\.?$)", kFlags);
    if (std::regex_search(text, m, kControlled))
        return asMod(line, "Enemies " + m[1].str() + "% additional damage taken when having at least 1 crowd control types",
                     "Only on a build that puts a control effect on enemies (Slow, Weaken, Frostbite ...)");
    if (has(text, kResistance)) return asMod(line, text);
    static const std::regex kShorter(R"(^(-[\d.]+)% duration for damage over time effects received by rare monsters\.?$)", kFlags);
    if (std::regex_search(text, m, kShorter))
        return asMod(line, m[1].str() + "% additional duration of Damage Over Time on enemies", "Only where your damage depends on how long it lasts, as stacks that are not full");
    // Times what the Config's enemy has.
    static const std::regex kMore(R"(^(\+[\d.]+% additional) (?:monster (armor|(?:fire|cold|lightning|erosion|elemental) resistance)|(armor) for monsters)\.?$)", kFlags);
    if (std::regex_search(text, m, kMore)) return asMod(line, m[1].str() + " monster " + lower(m[2].matched ? m[2] : m[3]));
    static const std::regex kUnlucky(R"(^when (?:magic and )?rare monsters hit a target, they will give the target unlucky evasion for [\d.]+ ?s\.?$)", kFlags);
    if (has(text, kUnlucky)) return asMod(line, "Monsters give you Unlucky Evasion", "While monsters are hitting you: your evasion is rolled twice, the worse one kept");
    static const std::regex kCursed(R"(^([+-][\d.]+)% additional damage taken for cursed rare monsters\.?$)", kFlags);
    if (std::regex_search(text, m, kCursed))
        return asMod(line, "Cursed enemies " + m[1].str() + "% additional damage taken", "Only on a build that Curses enemies");
    // On top of the monsters' 5% and 150% (Defence.cpp).
    static const std::regex kCrits(R"(^\+([\d,]+) base critical strike rating(?: and \+([\d.]+)% critical strike damage)? for monsters\.?$)", kFlags);
    if (std::regex_search(text, m, kCrits)) {
        std::string rating = m[1];
        std::erase(rating, ',');
        MapLine read = asMod(line, "+" + rating + " enemy Critical Strike Rating", "On top of the monsters' own 5% chance, or your Config's");
        if (m[2].matched) read.lines.push_back("+" + m[2].str() + "% enemy Critical Strike Damage");
        return read;
    }
    // "Rare monsters take -90% additional damage from attacks dealt from more than 6 m away": by where the Config puts you.
    static const std::regex kFar(R"(^rare monsters take ([+-][\d.]+)% additional damage from attacks dealt from more than ([\d.]+) ?m away\.?$)", kFlags);
    if (std::regex_search(text, m, kFar))
        return asMod(line, m[1].str() + "% additional attack damage beyond " + m[2].str() + " m",
                     "Only for attacks, with the Config's distance to the enemy over " + m[2].str() + " m");
    // tlidb Affliction: 1% additional Damage Over Time taken for each point, at most 100. ASSUMED: it has built up.
    if (has(text, kAffliction)) return asMod(line, "+100% additional Damage Over Time taken", "At 100 Affliction, near Rare monsters");
    return std::nullopt;
}

// Blessings, Fervor and Blur lost (owner, 2026-12-25; mechanics/StackLoss.cpp): the parser reads the game's own words, and how
// fast the build gains them back says what is left.
std::optional<MapLine> stackLossLine(const MapLine& line) {
    static const std::regex kEvery(R"(^you lose \d+ stacks? of (?:[a-z]+ )?blessing every\b)", kFlags);
    static const std::regex kGained(R"(^every \d+ stack\S* of .*\bblessing removes \d+\b)", kFlags);
    static const std::regex kDuration(R"(^-[\d.]+% (?:[a-z]+ )?blessing duration for you\.?$)", kFlags);
    static const std::regex kDrain(R"(^when having at least \d+ fervor rating, you lose\b)", kFlags);
    static const std::regex kWait(R"(^unable to gain fervor for\b)", kFlags);
    static const std::regex kBlur(R"(^you lose [\d.]+ blur rating every second\b)", kFlags);
    if (has(line.text, kEvery)) return asMod(line, line.text, "By how fast this build gains them back");
    if (has(line.text, kGained)) return asMod(line, line.text, "Lost as they are gained: only on a build that uses them up or loses them");
    if (has(line.text, kDuration)) return asMod(line, line.text, "Only on a build whose gains come further apart than they last");
    if (has(line.text, kDrain)) return notCounted(line, "You keep gaining Fervor Rating while you fight");   // owner, 2026-12-25
    if (has(line.text, kWait)) return asMod(line, line.text, "Only on a build whose Fervor is consumed");
    if (has(line.text, kBlur)) return asMod(line, line.text, "On top of the 10 it loses by itself");
    return std::nullopt;
}

// Rare monsters that live longer: healed once, or with Energy Shield as a share of their Life, both like that much more Life
// (owner, 2026-12-25). "Rare monsters take -40% additional damage for every 40% Energy Shield and Life lost. Takes effect up to
// 1 time(s)": the last 60% takes 1 / 0.6 as long, 1.4 times in all.
std::optional<MapLine> longerLife(const MapLine& line) {
    static const std::regex kHeals(R"(\brare monsters (?:additionally )?restore (?:additional life equal to )?([\d.]+)% max life within\b)", kFlags);
    static const std::regex kShield(R"(^adds energy shield equal to ([\d.]+)% of (?:max )?life to (?:magic and )?rare monsters\.?$)", kFlags);
    static const std::regex kTougher(R"(^rare monsters take -([\d.]+)% additional damage for every ([\d.]+)% energy shield and life lost\. takes effect up to 1 time)", kFlags);
    std::smatch m;
    MapLine read = line;
    read.kind = Kind::Counted;
    if (std::regex_search(line.text, m, kHeals) || std::regex_search(line.text, m, kShield)) {
        read.extraLife = std::stod(m[1]) / 100.0;
    } else if (std::regex_search(line.text, m, kTougher) && std::stod(m[1]) < 100.0) {
        const double less = std::stod(m[1]) / 100.0, left = std::max(0.0, 1.0 - std::stod(m[2]) / 100.0);
        read.extraLife = left / (1.0 - less) - left;
    } else {
        return std::nullopt;
    }
    read.note = "Longer kills, the same DPS";
    return read;
}

// What the tab leaves out on purpose (owner, 2026-12-25): what is up only some of the time, the domes, and what protects Normal
// and Magic monsters only, for it measures against Rare ones.
std::optional<MapLine> leftOut(const MapLine& line) {
    static const std::regex kOthers(R"(^normal and magic monsters? gain\b|\bfor all non-elite enemies\b|^adds energy shield equal to [\d.]+% of (?:max )?life to magic monsters\.?$)", kFlags);
    static const std::regex kDome(R"(\bprotective dome\b)", kFlags);
    static const std::regex kAvoid(R"(\bdamage avoidance chance\b)", kFlags);
    static const std::regex kFull(R"(\badditional damage taken for full life rare monsters\b)", kFlags);
    static const std::regex kBuffer(R"(\binjury buffer for rare monsters\b)", kFlags);
    static const std::regex kFaster(R"([+][\d.]+% (?:additional )?attack, cast, and movement speed\b)", kFlags);
    static const std::regex kEvades(R"(% evasion for you for [\d.]+ ?s every \d+ time\S* you evade\b|\bnext attack cannot be evaded\b)", kFlags);
    if (has(line.text, kOthers)) return notCounted(line, "Only Normal and Magic monsters");
    if (has(line.text, kDome)) return notCounted(line, "Only while you stand outside the dome");
    if (has(line.text, kAvoid)) return notCounted(line, "Up only some of the time");
    if (has(line.text, kFull)) return notCounted(line, "Only until your first hit");
    if (has(line.text, kBuffer)) return notCounted(line, "It puts your hits off for 4 s, it does not lower them");
    if (has(line.text, kFaster)) return notCounted(line, "They hit more often, not harder");
    if (has(line.text, kEvades)) return notCounted(line, "Up only some of the time");
    static const std::regex kOverTime(R"(^rare monsters take -[\d.]+% additional damage over time\b|^upon taking damage over time for the first time\b)", kFlags);
    if (has(line.text, kOverTime)) return notCounted(line, "Only for builds that deal Damage Over Time");
    return std::nullopt;
}

// "Monsters deal +15% additional damage to Life"; "Rare monsters deal +23% additional damage to Energy Shield for 4 s when they take
// Spell Damage": up while you deal it (ASSUMED: by the main skill).
std::optional<MapLine> poolDamageLine(const MapLine& line) {
    static const std::regex kPool(R"(^(?:rare )?monsters deal ([+-][\d.]+% additional) damage to (life|energy shield)(?: for [\d.]+ ?s when they take (attack|spell) damage)?\.?$)", kFlags);
    std::smatch m;
    if (!std::regex_search(line.text, m, kPool)) return std::nullopt;
    MapLine read = asMod(line, m[1].str() + " monster damage to " + title(m[2]));
    if (m[3].matched) {
        read.damageKind = title(m[3]);
        read.note = "Only on a build whose main skill deals " + read.damageKind + " Damage";
    }
    return read;
}

// Read, but with a number or a state no source gives: said in its own words.
std::optional<MapLine> knownGap(const MapLine& line) {
    // tlidb: Maim "a special Trauma ... Increases Maim Damage taken when moving", Rot "a special Wilt ... bypass Energy Shield".
    static const std::regex kMaim(R"(\bchance to inflict maim on you\b)", kFlags), kRot(R"(\bchance to inflict rot on you\b)", kFlags);
    // Owner, 2026-12-25: too conditional to count.
    static const std::regex kOnHit(R"(\bmonsters (?:reduce the target's|capture \d+ stack\S* of) focus blessing\b|\breduce the target's fervor rating\b)", kFlags);
    if (has(line.text, kOnHit)) return notCounted(line, "Only when a monster hits you");
    if (has(line.text, kMaim)) return notCounted(line, "Physical Damage Over Time, more while you move; how much is not known");
    if (has(line.text, kRot)) return notCounted(line, "Erosion Damage Over Time that bypasses Energy Shield; how much is not known");
    return std::nullopt;
}

const char* const kDepends = "Depends on the monster";
const char* const kNotRead = "The calculation does not read this wording";

// Why a line none of the rules above count is left out, in place of the two notes above; no note: it is about drops or what appears.
// Boss-only lines, enhanced Rares and Dark Surge Eruptions stay out by the owner's choice (2026-12-25).
MapLine withReason(MapLine line) {
    struct Reason {
        std::regex wording;
        const char* note;
    };
    static const char* const kActivity = "Only during this activity";
    static const std::vector<Reason> kReasons = {
        {std::regex(R"(\bplane anchor\b|\bbonus supply\b|\bcreation crystals will be recorded\b|\bto spawn \d+ additional (?:dazzling moonlight casket|statue)\b|^\+[\d.]+% additional drop quantity during trial of the gods\b|\bon the minimap\b)", kFlags), nullptr},
        // The Void Chart's: what an activity's monsters are, then how the activity itself goes.
        {std::regex(R"(\bless damage lunari rare monsters take\b|\bcreation sentries take\b|\bsand pirates take\b|\bsecurity personnel(?: gain\b|$)|\bescort bodyguards? are replaced\b|\brandom raid effects\b)", kFlags), kActivity},
        {std::regex(R"(\blunaria gameplay\b|\bclockwork ballet\b|\bvigil procession travel speed\b|\bdark surge erupt\w*(?: up to\b| has a\b| for the first time\b)|\bescort bodyguards?\b|\bbounty orders?\b|\bmight sentinel\b|\bfrom reinforcements\b)", kFlags), nullptr},
        {std::regex(R"(\bhave a [\d.]+% chance to be enhanced\b)", kFlags), "Only some of the Rare monsters"},
        {std::regex(R"(\bfor each dark surge eruption\b)", kFlags), "It builds up during the map"},
        {std::regex(R"(\bdivine blessing\b)", kFlags), "Only during Trial of the Gods"},
        {std::regex(R"(^(?:in netherrealm stages, )?bosses (?:take|have)\b|\bstage final bosses\b|\bsafari boss defeated\b)", kFlags), "Only against bosses"},
        {std::regex(R"(\btrial: god of (?:might|machines|war)\b|\bstatue of machines\b|\btrial stacks\b|\bwraiths?\b|\bvorax-infected\b|\bcorroded by dark surge\b|\bdyed snow monsters?\b|\bcages of original sin\b|\bstacks? of fright\b)", kFlags), kActivity},
        {std::regex(R"(\bphantom flames\b|\bvoid rifts\b|\bsoul orbs\b|\bfetid swamp\b|\bcast frigid transmission\b)", kFlags), "How much damage it deals is not known"},
        {std::regex(R"(\battack and cast speed are significantly increased\b)", kFlags), "They hit more often, not harder"},
        {std::regex(R"(^\+[\d.]+% skill area for (?:magic and )?rare monsters\b)", kFlags), "They reach further, they do not hit harder"},
        {std::regex(R"(^magic monsters reap\b)", kFlags), "Only when a monster hits you"},
        {std::regex(R"(\blose [\d.]+ affliction for every\b)", kFlags), "Only for builds that inflict Affliction"},
    };
    if (line.kind != Kind::NotCounted || (line.note != kDepends && line.note != kNotRead)) return line;
    for (const Reason& reason : kReasons) {
        if (!has(line.text, reason.wording)) continue;
        if (reason.note) line.note = reason.note;
        else line = {.text = line.text};
        break;
    }
    return line;
}

} // namespace

static MapLine readLine(const std::string& given) {
    static const std::regex kKey(R"(^[a-z_]+\|[a-z_]+\|\d+$)", kFlags);
    static const std::regex kStage(R"(^in netherrealm stages, )", kFlags);
    static const std::regex kElsewhere(R"(\bin tartarus in riot\b|\bin the overrealm\b|\boperating theater\b)", kFlags);
    static const std::regex kYou(R"(\bfor you\b\.?|\bfor the player\b)", kFlags);
    static const std::regex kPlayers(R"(\byou\b|\byour\b|\bplayers?\b)", kFlags);
    static const std::regex kCombat(
        R"(\b(damage|life|resistances?|speed|critical|avoid\w*|block|affliction|mana|energy shield|armor|evasion|evaded|injury|regeneration|recovery|blessings?|blinded|frosted|numbed|aura|blur|weakened|paralysis|paraly[sz]ed|scorch|maim|rot|slow|fervor|stronger|curses?|cooldown|immune|ailments?|penetrat\w*|reflect\w*|shield|regain|barrier|vengeful spirit)\b)", kFlags);
    static const std::regex kMonsters(R"(\bmonsters?\b)", kFlags);
    MapLine line;
    line.text = given;
    if (given.empty() || has(given, kKey)) {
        line.kind = Kind::Unreadable;
        line.note = "The game's log has no text for it";
        return line;
    }
    // The game in Chinese, Russian, ...: only the English wording is known, so it must not pass for a drop line.
    if (std::ranges::any_of(given, [](char c) { return static_cast<unsigned char>(c) >= 0x80; })) {
        line.kind = Kind::Unreadable;
        line.note = "Only the game's English text is read";
        return line;
    }
    // Drops and what appears in the stage; wording that is neither that nor known is said, not passed over ("they reduce the
    // target's Fervor Rating by 50").
    static const std::regex kLoot(
        R"(\bdrop\w*\b|\bappear\w*\b|\breplicat\w*\b|\bchests?\b|\brewards?\b|\bstage\b|\bgroups?\b|\bchance to have\b|\bcube of rapacity\b|\btrial\b|\bwandering around\b|\badditional rare monsters\b|\bdrones?\b|\bnexus\w*\b)", kFlags);
    if (!has(given, kCombat)) return has(given, kLoot) ? line : notCounted(line, has(given, kMonsters) && !has(given, kPlayers) ? kDepends : kNotRead);
    // "The stage has 1 more Rare monsters with Cold Blessing": who else is there, named after a combat word.
    static const std::regex kMore(R"(^the stage has \d+ more )", kFlags);
    if (has(given, kMore)) return line;
    if (has(given, kElsewhere)) return notCounted(line, "Only in its own part of the map");
    const std::string text = std::regex_replace(given, kStage, "");
    if (auto read = stackingLine(line)) return *read;
    if (auto read = stateLine(line)) return *read;
    if (auto read = ailmentLine(line)) return *read;
    if (auto read = curseLine(line)) return *read;
    if (auto read = afterAilmentLine(line)) return *read;
    if (auto read = whileCursedLine(line)) return *read;
    if (auto read = stackLossLine(line)) return *read;
    if (auto read = longerLife(line)) return *read;
    if (auto read = leftOut(line)) return *read;
    if (auto read = poolDamageLine(line)) return *read;
    if (auto read = knownGap(line)) return *read;
    if (auto read = triggeredLine(line)) return *read;
    if (auto read = plainLine(line)) return *read;
    if (auto read = monsterLine(line, text)) return *read;
    // "-30% additional Cold Damage for you": the build's own line. Anything with a clause around it is not guessed at.
    static const std::regex kPlain(R"(^[+-][\d.]+%? [a-z ,]+ for you\.?$)", kFlags);
    if (has(text, kPlain)) {
        std::string mod = std::regex_replace(text, kYou, "");
        while (!mod.empty() && mod.back() == ' ') mod.pop_back();
        return asMod(line, mod);
    }
    return notCounted(line, has(text, kPlayers) ? kNotRead : kDepends);
}

MapLine readMapLine(const std::string& given) {
    // What starts when one of them dies stays with you in every fight.
    static const std::regex kRare(R"(\brare monsters?\b|^elites take\b)", kFlags), kDefeated(R"(\b(?:are defeated|defeating)\b)", kFlags);
    MapLine line = withReason(readLine(given));
    line.elites = line.kind == Kind::Counted && has(given, kRare) && !has(given, kDefeated);
    if (line.elites) line.ranks = ranksOf(given);
    if (line.kind == Kind::NotCounted) line.mobs = mobsOf(given);
    return line;
}

namespace {

nlohmann::json onMap(nlohmann::json build, int level, const std::vector<const MapLine*>& lines) {
    if (level > 0) {
        nlohmann::json& config = build["config"];
        if (!config.is_object()) config = nlohmann::json::object();
        nlohmann::json& vars = config["vars"];
        if (!vars.is_object()) vars = nlohmann::json::object();
        vars["enemy level"] = level;
        vars.erase("enemy accuracy");   // the level's own
    }
    if (!build.contains("extra_lines") || !build["extra_lines"].is_array()) build["extra_lines"] = nlohmann::json::array();
    for (const MapLine* line : lines)
        for (const std::string& mod : line->lines) build["extra_lines"].push_back(mod);
    return build;
}

// The build without its Config's damage caps: they lower each skill on its own, the game all of them together.
nlohmann::json withoutCaps(nlohmann::json build) {
    if (!build.contains("config") || !build["config"].is_object()) return build;
    const auto flags = build["config"].find("flags");
    if (flags == build["config"].end() || !flags->is_array()) return build;
    nlohmann::json kept = nlohmann::json::array();
    for (const auto& flag : *flags)
        if (flag != "damage cap" && flag != "damage cap per window") kept.push_back(flag);
    *flags = std::move(kept);
    return build;
}

// The game's damage cap on all the skills together: each skill's hits played frame by frame as the Dummy tab plays them
// (five minutes, always the same rolls), scaled, added up and cut to 3T in every 6 frames. Where the windows start is
// unknown, so it is the average over the six starts. The share kept scales the exact average, so an uncapped build keeps
// its DPS to the digit. Ill Omen's and Onset of Depravity's True Damage is not capped (withDamageCap, SkillDps.cpp).
// ASSUMED: skills that share your time in a rotation are spread evenly over it.
struct Played {
    double dps = 0.0, free = 0.0;   // `free`: what the cap does not touch
    std::vector<double> frames;     // the rest, frame by frame
};

constexpr double kPlayedSeconds = 300.0;

Played play(const FullDpsResult& full, const Config& config) {
    Played played{full.dps};
    std::vector<double>& frames = played.frames;
    double& free = played.free;
    for (const FullDpsPart& part : full.parts) {
        const double scale = part.result.dps > 0.0 ? part.dps / part.result.dps : 0.0;
        if (scale <= 0.0) continue;
        const double open = std::min(part.result.dps, (config.flag("ill omen") ? part.result.illOmenDps : 0.0) +
                                                          (config.flag("onset of depravity") ? part.result.depravityDps : 0.0));
        free += open * scale;
        DummySettings settings;
        settings.seconds = kPlayedSeconds;
        const std::vector<double> own = simulateDummyRun({&part.result}, settings, 0).frames;
        frames.resize(std::max(frames.size(), own.size()), 0.0);
        const double capped = scale * (1.0 - open / part.result.dps);
        for (std::size_t f = 0; f < own.size(); ++f) frames[f] += own[f] * capped;
    }
    return played;
}

// Whether the cap can touch it at all: all of the damage together would fill a window.
bool nearCap(double dps) { return dps * kPlayedSeconds > constants::kDamageCapPerWindow; }

void capDps(MapSide& side, const Played& played, double damageFactor) {
    using namespace constants;
    side.dps = side.uncappedDps = played.dps * damageFactor;
    if (!nearCap(side.uncappedDps)) return;
    const std::vector<double>& frames = played.frames;
    const double free = played.free * damageFactor;
    double kept = 0.0, total = 0.0;
    long windows = 0, over = 0;
    const auto size = static_cast<std::size_t>(kDamageCapFrames);
    for (std::size_t start = 0; start < size; ++start)
        for (std::size_t f = start; f + size <= frames.size(); f += size) {
            double sum = 0.0;
            for (std::size_t k = f; k < f + size; ++k) sum += frames[k] * damageFactor;
            total += sum;
            kept += std::min(sum, kDamageCapPerWindow);
            over += sum >= kDamageCapPerWindow;
            ++windows;
        }
    if (total <= 0.0) return;
    side.dps = free + std::min((side.uncappedDps - free) * kept / total, kDamageCapPerSecond);
    side.cappedWindows = static_cast<double>(over) / static_cast<double>(windows);
}

// `cap`: the capped DPS too (a line's own row does not need it).
MapSide sideOf(const GameData& data, const nlohmann::json& given, double damageFactor, bool cap) {
    MapSide side;
    const nlohmann::json build = withoutCaps(given);
    const BuildState state = loadBuild(data, build);
    if (state.main.name.empty()) {
        side.defences = calculateDefences(state);
        return side;
    }
    const DpsOnly dpsOnly;   // no sheet
    const SkillDpsResult main = calculateMainSkillDps(state);
    side.defences = main.defences;
    const FullDpsResult full = calculateFullDps(data, build, &main);
    if (cap && nearCap(full.dps * damageFactor)) capDps(side, play(full, state.config), damageFactor);
    else side.dps = side.uncappedDps = full.dps * damageFactor;
    return side;
}

// DPS against each rank of the map's own monsters and of each activity's: a calculation for each different set of lines, and the
// lines on all damage as factors after it. The map's lines are taken to reach an activity's monsters too ("In Netherrealm stages").
std::vector<MapReport::Mobs> mobTable(const GameData& data, const nlohmann::json& build, const MapSetup& setup, const std::vector<MapReport::Row>& rows) {
    std::vector<MapReport::Mobs> table{{}};
    for (const std::string& activity : setup.activities) table.push_back({activity});
    std::map<std::string, Played> done;
    for (std::size_t r = 0; r < 4; ++r) {
        const unsigned rank = 1u << r;
        std::vector<const MapLine*> mods;
        std::vector<MapLine> extra;
        extra.reserve(rows.size());
        double everywhere = 1.0;
        for (const MapReport::Row& row : rows) {
            if (row.line.mobs && (row.line.mobs->ranks & rank)) {
                const MapLine::Mobs& mobs = *row.line.mobs;
                if (!mobs.lines.empty()) mods.push_back(&extra.emplace_back(MapLine{.lines = mobs.lines}));
                for (MapReport::Mobs& m : table)
                    if (!mobs.activity.empty() && mobs.activity == m.activity) m.factor[r] *= mobs.damageFactor;
                if (mobs.activity.empty()) everywhere *= mobs.damageFactor;
            }
            if (!(row.line.ranks & rank)) continue;
            everywhere *= row.line.damageFactor;
            if (!row.line.lines.empty()) mods.push_back(&row.line);
        }
        nlohmann::json at = withoutCaps(onMap(build, setup.level, mods));
        // The Config's Elite switch is the dummy's: here the column says it.
        nlohmann::json flags = nlohmann::json::array();
        if (at.contains("config") && at["config"].is_object() && at["config"].contains("flags"))
            for (const auto& flag : at["config"]["flags"])
                if (flag != "not fighting an elite" && flag != "a boss is nearby") flags.push_back(flag);
        if (rank & (kNormalRank | kMagicRank)) flags.push_back("not fighting an elite");
        if (rank == kBossRank) flags.push_back("a boss is nearby");
        at["config"]["flags"] = std::move(flags);
        const std::string key = nlohmann::json{at["config"]["flags"], at["extra_lines"]}.dump();
        auto played = done.find(key);
        if (played == done.end()) {
            const BuildState state = loadBuild(data, at);
            Played p;
            if (!state.main.name.empty()) {
                const DpsOnly dpsOnly;
                const SkillDpsResult main = calculateMainSkillDps(state);
                const FullDpsResult full = calculateFullDps(data, at, &main);
                p = nearCap(full.dps * 10.0) ? play(full, state.config) : Played{full.dps};   // x10: lines may add damage too
            }
            played = done.emplace(key, std::move(p)).first;
        }
        for (MapReport::Mobs& m : table) {
            MapSide side;
            capDps(side, played->second, everywhere * m.factor[r]);
            m.dps[r] = side.dps;
            m.uncapped[r] = side.uncappedDps;
        }
    }
    return table;
}

// The worst change of a damage type's max hit, the same with the monsters' crits averaged in, or damage over time survived.
double toughnessChange(const Defences& before, const Defences& after) {
    double worst = 0.0;
    auto compare = [&](double a, double b) {
        if (!(a > 0.0) || std::isinf(a)) return;
        const double change = b / a - 1.0;
        if (std::abs(change) > 1e-9 && (worst == 0.0 || change < worst)) worst = change;
    };
    for (const auto type : {&Defences::physicalEhp, &Defences::fireEhp, &Defences::coldEhp, &Defences::lightningEhp, &Defences::erosionEhp}) {
        compare((before.*type).maxHit, (after.*type).maxHit);
        compare((before.*type).averageHit, (after.*type).averageHit);
        compare((before.*type).dotEhp, (after.*type).dotEhp);
    }
    return worst;
}

// Any other defence of the tab's list.
bool otherChange(const Defences& a, const Defences& b) {
    const auto stats = [](const Defences& d) {
        return std::array{d.maxLife, d.maxEnergyShield, d.armorReduction, d.evadeChance, d.spellEvadeChance, d.attackBlock, d.spellBlock,
                          d.fire.effective, d.cold.effective, d.lightning.effective, d.erosion.effective, d.lifeRegain, d.shieldRegain,
                          d.lifeRegain > 0.0 ? d.lifeRegainInterval : 0.0, d.shieldRegain > 0.0 ? d.shieldRegainInterval : 0.0, d.lifeRegenPerSecond, d.manaRegenSpeedMultiplier, d.barrierShield, d.barrierAbsorption,
                          d.maxEnergyShield > 0.0 ? d.energyShieldChargeSpeedMultiplier : 0.0, d.maxEnergyShield > 0.0 ? d.energyShieldChargeIntervalMultiplier : 0.0};
    };
    const auto before = stats(a), after = stats(b);
    return !std::ranges::equal(before, after, [](double x, double y) { return std::abs(x - y) < 1e-9; });
}

} // namespace

MapReport netherrealmReport(const GameData& data, const nlohmann::json& build, const MapSetup& setup) {
    MapReport report;
    std::vector<const MapLine*> mods;
    double damageFactor = 1.0, extraLife = 0.0;
    report.rows.reserve(setup.lines.size());
    for (const std::string& text : setup.lines) report.rows.push_back({readMapLine(text)});
    if (setup.level >= kDeepSpaceLevel)
        for (MapReport::Row& row : report.rows) {
            for (MapLine::Ailment& a : row.line.ailments) std::ranges::replace(a.lines, std::string(kScorched), std::string(kScorchedDeepSpace));
            if (!row.line.ailments.empty()) linesOf(row.line);
        }
    applyImmunities(data, build, report.rows);
    applyDamageKind(data, build, report.rows);
    applyControl(report.rows);
    applyStrongest(report.rows);
    applyNeeds(report.rows);
    for (const MapReport::Row& row : report.rows) {
        if (!row.line.lines.empty()) mods.push_back(&row.line);
        damageFactor *= row.line.damageFactor;
        report.lifeFactor *= row.line.lifeFactor;
        extraLife += row.line.extraLife;
    }
    report.lifeFactor *= 1.0 + extraLife;   // shares of the same Life: they add up
    report.town = sideOf(data, build, 1.0, true);
    report.map = sideOf(data, onMap(build, setup.level, mods), damageFactor, true);
    if (report.town.dps > 0.0)
        report.killTime = report.map.dps > 0.0 ? report.lifeFactor * report.town.dps / report.map.dps
                                               : std::numeric_limits<double>::infinity();
    report.mobs = mobTable(data, build, setup, report.rows);
    // Each line on its own, on the map's level.
    if (mods.empty()) {
        for (MapReport::Row& row : report.rows) row.damage = row.line.damageFactor - 1.0;
        return report;
    }
    const MapSide bare = sideOf(data, onMap(build, setup.level, {}), 1.0, false);
    for (MapReport::Row& row : report.rows) {
        row.damage = row.line.damageFactor - 1.0;
        if (row.line.lines.empty()) continue;
        const MapSide with = sideOf(data, onMap(build, setup.level, {&row.line}), 1.0, false);
        if (bare.uncappedDps > 0.0) row.damage = with.uncappedDps / bare.uncappedDps - 1.0;
        row.toughness = toughnessChange(bare.defences, with.defences);
        row.other = otherChange(bare.defences, with.defences);
    }
    return report;
}

} // namespace tob
