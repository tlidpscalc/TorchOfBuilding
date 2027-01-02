#include "PriceCheck.h"

#include "CraftDialog.h"
#include "HeroEditor.h"

#include <QString>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <regex>
#include <set>

namespace gamelog {

namespace {

const std::string kSearch = "----Socket SendMessage STT----XchgSearchPrice";
const std::string kEnd = "----Socket SendMessage End----";

long long number(const std::string& s) {
    try {
        return s.empty() ? 0 : std::stoll(s);
    } catch (...) {
        return 0;
    }
}

double decimal(const std::string& s) {
    try {
        return s.empty() ? 0 : std::stod(s);
    } catch (...) {
        return 0;
    }
}

// A filter's values in order: each param's min when set, else its max (Reaps' "1 s Recovery Time" is sent as a max).
std::vector<double> paramValues(const Node& filter) {
    std::vector<double> out;
    if (const Node* params = filter.get("params"))
        for (const Node& p : params->kids) {
            if (p.val("minSet") == "true") out.push_back(decimal(p.val("min")));
            else if (p.val("maxSet") == "true") out.push_back(decimal(p.val("max")));
        }
    return out;
}

// "101010111_d1_mt3", "112212|101010011_d1_mt6", "637013_mt6": the stat id, the part (mtN) and how many values (dN).
// A slate talent: "11649_GetEffectScale[]*16_352214_GetEffectScale[]*16", "600360_GetRoundInt[GetEffectScale[]*1]":
// each stat with its value.
PriceCheck::Line talentLine(const std::string& refer) {
    PriceCheck::Line line;
    static const std::regex kStat(R"((\d+)_Get[A-Za-z]+\[[^*]*\*(-?[0-9.]+))");
    for (auto it = std::sregex_iterator(refer.begin(), refer.end(), kStat); it != std::sregex_iterator(); ++it) {
        line.stats.push_back(number((*it)[1].str()));
        line.values.push_back(decimal((*it)[2].str()));
    }
    // What is left is "<stat>_<value>" pairs (A Corner of Divinity's "110140002_GetEffectScale[]*8_210150448_-80",
    // the owner's, 2026-12-06).
    const std::string rest = std::regex_replace(refer, kStat, "");
    std::vector<std::string> tokens;
    static const std::regex kToken(R"(-?[0-9.]+)");
    for (auto it = std::sregex_iterator(rest.begin(), rest.end(), kToken); it != std::sregex_iterator(); ++it) tokens.push_back(it->str());
    for (std::size_t i = 0; i + 1 < tokens.size(); i += 2) {
        line.stats.push_back(number(tokens[i]));
        line.values.push_back(decimal(tokens[i + 1]));
    }
    if (!line.stats.empty()) line.stat = line.stats.front();
    return line;
}

// A talent as "<stat>_<value>" pairs, or a bare stat with no value (a Nether King talent: "6468653_18_101010687_18",
// "187372688"; Pedigree of Gods' core talent "101010337_35_200000178_-10").
PriceCheck::Line pairLine(const std::string& refer) {
    PriceCheck::Line line;
    std::vector<std::string> parts;
    for (std::size_t at = 0; at <= refer.size();) {
        const std::size_t bar = std::min(refer.find('_', at), refer.size());
        parts.push_back(refer.substr(at, bar - at));
        at = bar + 1;
    }
    for (const std::string& part : parts) line.bare.push_back(number(part));
    for (std::size_t i = 0; i < parts.size(); i += 2) {
        line.stats.push_back(number(parts[i]));
        if (i + 1 < parts.size()) line.values.push_back(decimal(parts[i + 1]));
    }
    if (!line.stats.empty()) line.stat = line.stats.front();
    return line;
}

// A legendary or Nether King slate's row on key 49 (its legendary or core talent). Part 49.
PriceCheck::Line specialLine(const std::string& refer) {
    PriceCheck::Line line = refer.find("_Get") != std::string::npos ? talentLine(refer) : pairLine(refer);
    line.part = 49;
    return line;
}

// A belt's Blending line. The part goes with the ritual's id: 35 a core talent (3502xxx: the owner's Bunch) and 37 an
// aromatic one (3704xxx: the owner's Divine Grace, 2026-12-26); 34 a medium talent (3401xxx) and 36 the other core
// talents (3603xxx) are ASSUMED from that, no search with one seen yet.
bool isBlend(const PriceCheck::Line& line) { return line.part >= 34 && line.part <= 37; }

PriceCheck::Line lineOf(const std::string& refer, const std::vector<double>& values) {
    if (refer.find("_Get") != std::string::npos) return talentLine(refer);
    if (refer.find("_mt") == std::string::npos && refer.find("_d") == std::string::npos) return pairLine(refer);
    PriceCheck::Line line;
    const std::size_t bar = refer.find('|');
    const std::string rest = bar == std::string::npos ? refer : refer.substr(bar + 1);
    std::size_t i = 0;
    while (i < rest.size() && std::isdigit(static_cast<unsigned char>(rest[i]))) ++i;
    line.stat = number(rest.substr(0, i));
    if (const std::size_t mt = rest.find("_mt"); mt != std::string::npos) line.part = static_cast<int>(number(rest.substr(mt + 3)));
    std::size_t wanted = 0;
    for (std::size_t at = rest.find("_d"); at != std::string::npos; at = rest.find("_d", at + 2)) ++wanted;
    line.values.assign(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(std::min(wanted, values.size())));
    // A line of two stats with one value ("101010041_d1_816339584_d1_mt4" = 38, Old King's Crown and a wand, 2026-12-06):
    // both roll the same, so the one value is each's (ASSUMED).
    while (!line.values.empty() && line.values.size() < wanted) line.values.push_back(line.values.back());
    line.stats = {line.stat};
    // A belt's Blending Ritual named after a core talent: "<stat>_<talent id>_mt35" (the owner's Magic Girdle, Bunch);
    // a Vorax limb's grafted "[Gale] ..." line the same way: "376079584_21001100_mt6" (the owner's Vorax Head, 2026-12-06).
    if (const std::size_t bar = rest.find('_', i); (line.part == 35 || line.part == 36 || line.part == 6) && bar == i && !wanted)
        line.ref = number(rest.substr(i + 1, rest.find('_', i + 1) - i - 1));
    // A memory's Revived Affix: "_mt50_10044_5_3_d1_1", its revival's id after the part (10044 Artificial Moon:
    // Progress, the owner's card, 2026-12-06).
    if (const std::size_t mt = rest.find("_mt50_"); line.part == 50 && mt != std::string::npos) {
        line.ref = number(rest.substr(mt + 6));
        line.bare.clear();   // the numbers after the part: id, rarity, memory type, ...
        for (std::size_t at = mt + 6; at < rest.size();) {
            const std::size_t bar = std::min(rest.find('_', at), rest.size());
            line.bare.push_back(number(rest.substr(at, bar - at)));
            at = bar + 1;
        }
    }
    return line;
}

PriceCheck searchOf(const Node& dump, const std::string& time) {
    PriceCheck check;
    check.time = time;
    check.category = static_cast<int>(number(dump.val("typ3")));
    const Node* filters = dump.get("filters");
    for (const Node& f : filters ? filters->kids : std::vector<Node>{}) {
        const std::vector<double> values = paramValues(f);
        const double first = values.empty() ? 0 : values.front();
        switch (number(f.val("key"))) {
        case 4: check.base = number(f.val("refer")); break;
        case 16: check.legendary = number(f.val("refer")); break;
        case 1: check.level = static_cast<int>(first); break;
        case 2: check.energy = static_cast<int>(first); break;
        case 15: check.corroded = first >= 1; break;
        case 42: check.enhancement = static_cast<int>(first); break;
        case 43: check.traitLevel = static_cast<int>(first); break;
        case 58: check.revived = first >= 1; break;       // YES as 1..1, as Corroded (ASSUMED: only NO seen)
        case 59: check.baseRevived = first >= 1; break;
        case 5: check.lines.push_back(lineOf(f.val("refer"), values)); break;
        case 49: check.lines.push_back(specialLine(f.val("refer"))); break;
        case 25: check.influence = number(f.val("refer")); break;
        case 70: check.skill = static_cast<long long>(first); break;
        case 67: check.skillSlots = static_cast<int>(first); break;
        default: break;
        }
    }
    return check;
}

// Whether a search's values fit a line's text: its ranges hold them ("+(37–45) Intelligence"), or, for a line with no
// ranges ("+1 Fire Skill Level", "Adds 335 - 785 Base Trauma Damage"), each value is one of its numbers.
bool lineMatches(const std::vector<double>& values, const std::string& text) {
    static const std::regex kRange(R"(\((-?[0-9.]+)\s*(?:\xE2\x80\x93|-)\s*(-?[0-9.]+)\))");
    if (std::regex_search(text, kRange)) return rollsFit(values, text);
    static const std::regex kNumber(R"(-?[0-9]+(?:\.[0-9]+)?)");
    std::vector<double> numbers;
    for (auto it = std::sregex_iterator(text.begin(), text.end(), kNumber); it != std::sregex_iterator(); ++it)
        numbers.push_back(std::abs(std::stod(it->str())));
    return std::all_of(values.begin(), values.end(), [&](double v) {
        return std::any_of(numbers.begin(), numbers.end(), [&](double n) { return std::abs(n - std::abs(v)) < 1e-6; });
    });
}

bool hasStat(const nlohmann::json& stats, long long stat) {
    return stats.is_array() && std::any_of(stats.begin(), stats.end(), [&](const nlohmann::json& s) { return s.is_number() && s.get<long long>() == stat; });
}

const nlohmann::json* legendaryNamed(const nlohmann::json& legendaries, const std::string& name) {
    if (legendaries.contains(name)) return &legendaries[name];
    for (const auto& [_, l] : legendaries.items())
        if (l.value("name", "") == name) return &l;
    return nullptr;
}

// A crafted line: the family of the item's gear type (its prefixes or suffixes) that gives the stat, at the tier whose
// ranges hold the rolls, a craftable tier before the ones past T7 (affix_tiers.json "crafted": false, whose ranges can
// overlap the craftable ones); with none, the family's first row, and the import notes the nearest tier.
bool craftedAffix(const PriceCheck::Line& line, const nlohmann::json& typeData, const nlohmann::json& families, Affix& out,
                  std::string& note) {
    const char* side = line.part == 4 ? "suffixes" : "prefixes";
    const nlohmann::json* fallback = nullptr;
    const nlohmann::json* pick = nullptr;
    std::set<long long> fitting;
    const nlohmann::json rows = typeData.value(side, nlohmann::json::array());   // named: the picks point into it
    for (const auto& row : rows) {
        const long long family = row.value("family", 0LL);
        if (!hasStat(families.value(std::to_string(family), nlohmann::json()), line.stat)) continue;
        if (!fallback) fallback = &row;
        if (!lineMatches(line.values, row.value("text", ""))) continue;
        fitting.insert(family);
        if (!pick || (!pick->value("crafted", true) && row.value("crafted", true))) pick = &row;
    }
    if (!pick) pick = fallback;
    if (!pick) return false;
    const std::string tier = pick->value("tier", "");
    out.id = pick->value("family", 0LL) * 100 + (tier == "0+" ? 80 : std::atoll(tier.c_str()));
    out.values = line.values;
    if (fitting.size() > 1) note = "a line (stat " + std::to_string(line.stat) + ") fits " + std::to_string(fitting.size()) +
                                  " affixes of this gear type; check which one the item has";
    return true;
}

// The texts a legendary's line id can have (tier digit 0 corroded, 1 normal, 2 and 3 the lower tiers).
std::string legendaryText(long long affix, const nlohmann::json& known, const nlohmann::json& leg) {
    if (const auto lines = known.value("lines", nlohmann::json::object()); lines.contains(std::to_string(affix)))
        return lines[std::to_string(affix)].get<std::string>();
    for (const auto& def : leg.value("lines", nlohmann::json::array()))
        if (def.value("id", 0LL) == affix / 10) return legendaryLineText(def, static_cast<int>(affix % 10));
    return {};
}

// A legendary's lines: each searched stat to one of the legendary's line ids that gives it (each id once), the normal
// tier digit first, then the corroded one, then the lower tiers; the rolls must fit its text when it has one.
std::vector<Affix> legendaryAffixes(const PriceCheck& check, const nlohmann::json& known, const nlohmann::json& leg,
                                    const nlohmann::json& stats, std::vector<std::string>& notes) {
    std::set<long long> lineIds;
    for (const auto& def : leg.value("lines", nlohmann::json::array())) lineIds.insert(def.value("id", 0LL));
    const nlohmann::json pairs = leg.value("pair_ids", nlohmann::json::object());   // named: items() of a temporary dangles
    for (const auto& [_, options] : pairs.items())
        for (const auto& option : options)
            for (const auto& id : option) lineIds.insert(id.get<long long>());
    const nlohmann::json knownLines = known.value("lines", nlohmann::json::object());
    std::vector<long long> candidates;
    for (const auto& [id, s] : stats.items()) {
        const long long affix = number(id);
        if (lineIds.contains(affix / 10) || knownLines.contains(id)) candidates.push_back(affix);
    }
    std::vector<Affix> out;
    std::set<long long> used;
    // Each line is the version its roll fits, the normal one first: a corroded item's corrosion is how many lines are
    // corroded (none Void, one Arrogance, two Desecration; owner, 2026-12-06), as the log import counts them.
    const std::vector<int> order = {1, 0, 2, 3};
    for (const auto& line : check.lines) {
        if (isBlend(line) || line.part == 1 || line.part == 2 || line.part == 41) continue;   // Blending (blendingOf), base lines (baseAffixesOf)
        long long pick = 0;
        for (int digit : order) {
            for (long long affix : candidates) {
                if (affix % 10 != digit || used.contains(affix) || !hasStat(stats[std::to_string(affix)], line.stat)) continue;
                const std::string text = legendaryText(affix, known, leg);
                if (!line.values.empty() && !text.empty() && !lineMatches(line.values, text)) continue;
                pick = affix;
                break;
            }
            if (pick) break;
        }
        if (!pick) {
            notes.push_back("a line (stat " + std::to_string(line.stat) + ") this legendary doesn't roll was left out");
            continue;
        }
        if (pick % 10 == 0 && !check.corroded)
            notes.push_back("the search says not corroded, but a line's roll fits only its corroded version: check the item's corrosion");
        used.insert(pick);
        out.push_back({pick, line.values});
    }
    return out;
}

// The base lines a search sends ("_mt41" a weapon's TOWER Sequence line too): "_mt1" a base affix with its roll (a ring's "+(6–8)% Attack and Cast Speed"), "_mt2" a
// Corrosion Base (a Mutation: Lone Walker's Boots' "Has Hasten"; the owner's searches, 2026-12-06). Each becomes the
// affix id (item_ids.json "affixes", named through affix_stats.json "base") the log import reads, from the gear type's
// lists (any gear type's Corrosion Base for a legendary, as the log import looks).
void baseAffixesOf(const PriceCheck& check, const CraftData& data, const nlohmann::json* typeData, Item& it,
                   std::vector<std::string>& notes) {
    const nlohmann::json stats = data.affixStats.value("base", nlohmann::json::object());
    const nlohmann::json texts = data.itemIds.value("affixes", nlohmann::json::object());
    for (const auto& line : check.lines) {
        if (line.part != 1 && line.part != 2 && line.part != 41) continue;
        const char* key = line.part == 1 ? "base_affixes" : "corrosion_base";
        auto listed = [&](const std::string& text) {
            if (line.part == 41) {   // a TOWER Sequence line: crafting.json "tower_sequence"
                const nlohmann::json rows = data.crafting.value("tower_sequence", nlohmann::json::array());
                return std::any_of(rows.begin(), rows.end(), [&](const nlohmann::json& r) {
                    return (r.is_string() ? r.get<std::string>() : r.value("text", "")) == text;
                });
            }
            auto in = [&](const nlohmann::json& type) {
                const nlohmann::json list = type.value(key, nlohmann::json::array());
                return std::any_of(list.begin(), list.end(), [&](const nlohmann::json& t) { return t.is_string() && t.get<std::string>() == text; });
            };
            if (typeData) return in(*typeData);
            for (const auto& [_, type] : data.gearTypes.items())
                if (type.is_object() && in(type)) return true;
            return false;
        };
        long long pick = 0;
        for (const auto& [id, st] : stats.items()) {
            if (!hasStat(st, line.stat) || !texts.contains(id)) continue;
            const std::string text = texts[id].get<std::string>();
            if (listed(text) && lineMatches(line.values, text)) {
                pick = number(id);
                break;
            }
        }
        if (pick) (line.part == 41 ? it.tower : it.baseAffixes).push_back({pick, line.values});
        else notes.push_back(std::string("a ") + (line.part == 1 ? "base affix" : line.part == 41 ? "TOWER Sequence line" : "Corrosion Base") + " (stat " +
                             std::to_string(line.stat) + ") was left out");
    }
}

// The item level its affixes' tiers need, when the search's is lower (a T1 line needs 86; the panel's Item Level row
// can be lower than the item's, owner 2026-12-06).
void levelForTiers(const nlohmann::json& typeData, Imported& out) {
    if (!out.craft.is_object()) return;
    int level = out.craft.value("ilvl", 0);
    for (const char* side : {"prefixes", "suffixes"})
        for (const auto& a : out.craft.value(side, nlohmann::json::array()))
            for (const auto& row : typeData.value(side, nlohmann::json::array()))
                if (row.value("family", 0LL) == a.value("family", 0LL) && row.value("tier", "") == a.value("tier", "") &&
                    row.value("crafted", true))
                    level = std::max(level, row.value("level", 0));
    out.craft["ilvl"] = level;
}

// A belt's Blending Ritual: one named after a core talent ("[Bunch] ...") by the talent's id, a medium or aromatic one
// ("[Divine Grace] ...") by its stat.
void blendingOf(const PriceCheck& check, const CraftData& data, Imported& out) {
    for (const auto& line : check.lines) {
        if (!isBlend(line)) continue;
        std::string name;
        if (line.ref) {
            const nlohmann::json talent = data.itemIds.value("talents", nlohmann::json::object()).value(std::to_string(line.ref), nlohmann::json());
            if (talent.is_object()) name = talent.value("name", "");
        } else {
            const nlohmann::json rituals = data.affixStats.value("blending", nlohmann::json::object());
            for (const auto& [id, stats] : rituals.items())
                if (hasStat(stats, line.stat)) name = data.itemIds.value("affixes", nlohmann::json::object()).value(id, "");
        }
        const std::string text = name.empty() ? std::string() : blendingLine(data.crafting.value("blending", nlohmann::json::array()), name);
        if (text.empty() || !out.craft.is_object()) {
            out.notes.push_back("a Blending line (" + std::to_string(line.stat) + (line.ref ? "_" + std::to_string(line.ref) : std::string()) + ") was left out");
            continue;
        }
        out.craft["blending"] = {{"text", text}, {"values", nlohmann::json::array()}};
    }
}

// Made from First Aember: three of its lines are upgraded (tlidb). A roll that fits both versions reads as normal, so
// with fewer than three corroded the rest are the lines whose roll also fits the corroded version: first one whose
// normal version is a fixed number (Ralph's Laws' "Damage Penetrates 1% ..." was, its 30% Blessing Duration was not:
// the owner's card, 2026-12-06; ASSUMED as a rule), then in order. Whether any line changed.
bool aemberLines(Item& it, const nlohmann::json& known, const nlohmann::json& leg, std::vector<std::string>& notes) {
    static const std::regex kRange(R"(\((-?[0-9.]+)\s*(?:\xE2\x80\x93|-)\s*(-?[0-9.]+)\))");
    std::size_t corroded = 0;
    std::vector<std::size_t> fixed, ranged;
    for (std::size_t i = 0; i < it.prefixes.size(); ++i) {
        const Affix& a = it.prefixes[i];
        if (a.id % 10 == 0) {
            ++corroded;
            continue;
        }
        const std::string up = a.id % 10 == 1 ? legendaryText(a.id - 1, known, leg) : std::string();
        if (up.empty() || (!a.values.empty() && !lineMatches(a.values, up))) continue;
        (std::regex_search(legendaryText(a.id, known, leg), kRange) ? ranged : fixed).push_back(i);
    }
    std::vector<std::size_t> order = fixed;
    order.insert(order.end(), ranged.begin(), ranged.end());
    if (corroded >= 3 || order.empty()) return false;
    const std::size_t wanted = std::min<std::size_t>(3 - corroded, order.size());
    for (std::size_t k = 0; k < wanted; ++k) it.prefixes[order[k]].id -= 1;
    if (order.size() > wanted)
        notes.push_back("First Aember upgrades three lines; a roll here fits either version, so check which lines are upgraded");
    return true;
}

Imported legendaryCheck(const PriceCheck& check, const CraftData& data, Item& it) {
    const nlohmann::json known = data.itemIds.value("legendaries", nlohmann::json::object()).value(std::to_string(check.legendary), nlohmann::json());
    const nlohmann::json* leg = known.is_object() ? legendaryNamed(data.legendaries, known.value("name", "")) : nullptr;
    if (!leg) return {"", nullptr, {"a legendary the app doesn't know (game id " + std::to_string(check.legendary) + ")"}};
    it.slot = known.value("name", "");
    it.legendary = check.legendary;
    it.base = number(known.value("base", ""));
    std::vector<std::string> notes;
    it.prefixes = legendaryAffixes(check, known, *leg, data.affixStats.value("legendary", nlohmann::json::object()), notes);
    baseAffixesOf(check, data, nullptr, it, notes);
    Imported out = importItem(it, data, data.itemIds);
    // First Aember itself upgrades no lines through its Mutations; a glove made from it does.
    if (out.craft.is_object() && out.craft.value("corrosion", "") == "aember" && leg->value("slug", "") != "First_Aember" &&
        aemberLines(it, known, *leg, notes))
        out = importItem(it, data, data.itemIds);
    out.notes.insert(out.notes.begin(), notes.begin(), notes.end());
    const nlohmann::json base = data.itemIds.value("bases", nlohmann::json::object()).value(known.value("base", ""), nlohmann::json());
    const std::string type = base.is_object() ? base.value("type", "") : std::string();
    out.slot = data.gearTypes.contains(type) ? craftSlotForType(QString::fromStdString(type), data.gearTypes[type]).toStdString() : "";
    blendingOf(check, data, out);
    return out;
}

// A Vorax limb's grafted organ ("_mt6"): a legendary's line (affix_stats.json "legendary"), the normal version first,
// whose roll fits; a named one ("[Gale] ...") by the core talent id the search sends with it. The id the log import
// reads for an organ (legendary line id and tier digit). 0 when none fits.
long long voraxOrgan(const PriceCheck::Line& line, const CraftData& data) {
    const nlohmann::json stats = data.affixStats.value("legendary", nlohmann::json::object());
    std::string named;
    if (line.ref) {
        const nlohmann::json talent = data.itemIds.value("talents", nlohmann::json::object()).value(std::to_string(line.ref), nlohmann::json());
        if (!talent.is_object()) return 0;
        named = "[" + talent.value("name", "") + "]";
    }
    const std::map<long long, Graft> grafts = graftsById(data, data.itemIds);
    for (int digit : {1, 0})
        for (const auto& [id, st] : stats.items()) {
            const long long affix = number(id);
            if (affix % 10 != digit || !hasStat(st, line.stat)) continue;
            const auto graft = grafts.find(affix / 10);
            if (graft == grafts.end()) continue;
            const std::string text = legendaryLineText(graft->second.line, digit);
            if ((named.empty() || text.starts_with(named)) && (line.values.empty() || lineMatches(line.values, text))) return affix;
        }
    return 0;
}

Imported craftedCheck(const PriceCheck& check, const CraftData& data, Item& it) {
    const nlohmann::json base = data.itemIds.value("bases", nlohmann::json::object()).value(std::to_string(check.base), nlohmann::json());
    if (!base.is_object()) return {"", nullptr, {"a base the app doesn't know (game id " + std::to_string(check.base) + ")"}};
    const std::string type = base.value("type", "");
    const nlohmann::json& pool = base.value("vorax", false) ? data.vorax : data.gearTypes;
    if (!pool.contains(type)) return {"", nullptr, {"gear type " + type + " not in our data"}};
    it.slot = base.value("name", type);
    it.base = check.base;
    std::vector<std::string> notes;
    const nlohmann::json families = data.affixStats.value("families", nlohmann::json::object());
    bool suffixes = false;   // past the prefixes: the search lists the lines as the card does
    for (const auto& line : check.lines) {
        Affix affix;
        std::string note;
        suffixes = suffixes || line.part == 4;
        if (isBlend(line) || line.part == 1 || line.part == 2 || line.part == 41) {
            continue;   // the Blending line (blendingOf) and base lines (baseAffixesOf)
        } else if (line.part == 6 && base.value("vorax", false)) {
            // A grafted organ takes an affix slot where the card shows it (a Head's after its two prefixes, a Chest's
            // two before its one).
            if (const long long organ = voraxOrgan(line, data)) (suffixes ? it.suffixes : it.prefixes).push_back({organ, line.values});
            else notes.push_back("a grafted line (stat " + std::to_string(line.stat) + ") was left out");
        } else if (line.part != 3 && line.part != 4) {
            notes.push_back("a legendary line (stat " + std::to_string(line.stat) + ") on a crafted item was left out");
        } else if (!craftedAffix(line, pool[type], families, affix, note)) {
            notes.push_back("a line (stat " + std::to_string(line.stat) + ") no " + type + " " +
                            (line.part == 4 ? "suffix" : "prefix") + " gives was left out");
        } else {
            (line.part == 4 ? it.suffixes : it.prefixes).push_back(affix);
            if (!note.empty()) notes.push_back(note);
        }
    }
    baseAffixesOf(check, data, &pool[type], it, notes);
    Imported out = importItem(it, data, data.itemIds);
    out.notes.insert(out.notes.begin(), notes.begin(), notes.end());
    out.slot = craftSlotForType(QString::fromStdString(type), pool[type]).toStdString();
    blendingOf(check, data, out);
    levelForTiers(pool[type], out);
    return out;
}

}  // namespace

std::vector<PriceCheck> priceChecks(const std::string& text) {
    std::vector<PriceCheck> out;
    for (std::size_t at = text.find(kSearch); at != std::string::npos; at = text.find(kSearch, at + kSearch.size())) {
        const std::size_t end = text.find(kEnd, at);
        if (end == std::string::npos) break;
        // The line's clock: "[2026.12.06-14.08.22:430][813]..." at the start of the header's line.
        const std::size_t lineStart = text.rfind('\n', at) == std::string::npos ? 0 : text.rfind('\n', at) + 1;
        std::string time;
        if (text.compare(lineStart, 1, "[") == 0) time = text.substr(lineStart + 1, std::min<std::size_t>(19, text.size() - lineStart - 1));
        const std::size_t body = text.find('\n', at);
        if (body == std::string::npos || body > end) continue;
        for (const Node& dump : parseDumps(text.substr(body + 1, end - body - 1)))
            if (dump.get("filters")) out.push_back(searchOf(dump, time));
    }
    return out;
}

Imported importPriceCheck(const PriceCheck& check, const CraftData& data) {
    Item it;
    it.level = check.level;
    it.energy = check.energy;
    it.corroded = check.corroded;
    if (!check.legendary && !check.base) return {"", nullptr, {"a search with no item (a currency or material)"}};
    Imported out = check.legendary ? legendaryCheck(check, data, it) : craftedCheck(check, data, it);
    if (out.craft.is_object() && out.slot.empty()) {
        out.notes.push_back("no gear slot takes this item");
        out.craft = nullptr;
    }
    out.energy = check.energy;
    return out;
}

CheckKind kindOf(const PriceCheck& check) {
    if (check.category >= 174 && check.category <= 179) return CheckKind::Tartarus;
    if (check.category == 42 || (check.base >= 71001 && check.base <= 71003)) return CheckKind::Memory;
    if (check.category == 87 || check.category == 82 || check.category == 169 || std::any_of(check.lines.begin(), check.lines.end(), [](const auto& l) { return l.stats.size() > 1 || (l.part == 0 && l.stat); }))
        return CheckKind::Slate;
    return CheckKind::Gear;
}

namespace {

const char* const kMemoryNames[] = {"Memory of Origin", "Memory of Discipline", "Memory of Progress"};
constexpr int kMemoryCap[] = {10, 20, 30, 40, 50};

bool hasRange(const std::string& text) {
    static const std::regex kRange(R"(\((-?[0-9.]+)\s*(?:\xE2\x80\x93|-)\s*(-?[0-9.]+)\))");
    return std::regex_search(text, kRange);
}

// The memory's base stat: the stat's number NN among its type's five (Origin 1-5, Discipline 6-10, Progress 11-15),
// the Hero tab's base (NN - 1) % 5; -1 when none.
int memoryBase(long long stat, int type, const nlohmann::json& bases) {
    for (int nn = type * 5 + 1; nn <= type * 5 + 5; ++nn)
        if (hasStat(bases.value(std::to_string(nn), nlohmann::json()), stat)) return (nn - 1) % 5;
    return -1;
}

// What the searched affixes ask of a memory: how many fixed and random ones it holds, and the best tier among them.
struct MemoryNeeds {
    int fixed = 0, random = 0, bestTier = 9;
};

// Whether a memory of rarity `r` at `level` can hold them (the Hero tab's counts and best tiers by rarity; a random affix
// comes at levels 20 and 40).
constexpr int kMemoryAffixes[] = {0, 1, 1, 2, 2};   // fixed ones, and random ones at most
int randomAffixes(int r, int level) { return std::min(kMemoryAffixes[r], (level >= 20 ? 1 : 0) + (level >= 40 ? 1 : 0)); }
bool holds(int r, int level, const MemoryNeeds& needs) {
    static constexpr int kBestTier[] = {9, 3, 2, 1, 0};
    return needs.fixed <= kMemoryAffixes[r] && needs.random <= randomAffixes(r, level) && needs.bestTier >= kBestTier[r];
}

// Its rarity: the one whose base stat at the searched Enhancement Level is the searched value (the panel's Rarity row
// sends no value), boosted when the panel says its Base Stats were revived (rounded, as the Hero tab's revival
// boost). Several fit: the lowest that can hold the searched affixes. The search the panel makes as it opens has no
// level and may leave affixes out, so their count is a least one (a player's Magic ones at 20 and 13, their cards seen,
// were read as Ultimate at 10 and Epic at 6, 2027-01-02). None: Ultimate, with a note.
std::pair<int, int> memoryRarity(const PriceCheck& check, const std::string& baseText, double value, const MemoryNeeds& needs,
                                 std::vector<std::string>& notes, bool boosted) {
    auto base = [&](int r, int level) {
        const double plain = HeroEditor::baseStatValue(baseText, r, level);
        return boosted ? std::round(plain * HeroEditor::revivalBoost(r)) : plain;
    };
    // The Hero tab rounds base stats to whole numbers; the game shows some with a decimal (+23.7% Minion Attack and Cast
    // Speed on an Epic at level 20), so a value within half of it fits.
    const double tolerance = 0.51;
    const bool searched = check.enhancement >= 1;
    std::vector<std::pair<int, int>> fits;   // per rarity, lowest first, its highest level that fits
    for (int r = 0; r < 5; ++r) {
        if (searched && check.enhancement > kMemoryCap[r]) continue;
        for (int level = searched ? check.enhancement : kMemoryCap[r]; level >= (searched ? check.enhancement : 1); --level)
            if (std::abs(base(r, level) - value) < tolerance) {
                fits.emplace_back(r, level);
                break;
            }
    }
    if (fits.empty()) {
        notes.push_back(searched ? "its base stat's value fits no rarity at Enhancement Level " + std::to_string(check.enhancement) + "; check its rarity"
                                 : "its base stat's value fits no rarity and level; check them");
        return {4, searched ? std::min(check.enhancement, kMemoryCap[4]) : kMemoryCap[4]};
    }
    if (!searched) notes.push_back("its Enhancement Level was not searched (tick it in the price check); check its rarity and level");
    const auto able = std::find_if(fits.begin(), fits.end(), [&](const auto& f) { return holds(f.first, f.second, needs); });
    const auto others = std::count_if(fits.begin(), fits.end(), [&](const auto& f) { return holds(f.first, f.second, needs); });
    if (searched && (others > 1 || (!others && fits.size() > 1)))
        notes.push_back("its rarity is one of several its base stat fits; check its rarity");
    return able != fits.end() ? *able : fits.back();
}

// One searched affix as a row of the memory's `list` ("Fixed Affix", "Random Affix"): a memory affix id (item_ids.json
// "memories") that gives the stat, with a text the value fits, at a tier that list has; null when none.
nlohmann::json memoryAffix(const PriceCheck::Line& line, const nlohmann::json& pools, const CraftData& data, const char* list) {
    const nlohmann::json texts = data.itemIds.value("memories", nlohmann::json::object());
    const nlohmann::json stats = data.affixStats.value("memory", nlohmann::json::object());
    const nlohmann::json rows = pools.value(list, nlohmann::json::array());
    // The id table writes a two-line affix as one ("Immune to Ignite Damage -100% Ignite Effect received"), the pool
    // with " | " between its lines (the owner's Memory of Progress, 2026-12-06).
    auto joined = [](std::string s) {
        for (std::size_t at = s.find(" | "); at != std::string::npos; at = s.find(" | ", at)) s.replace(at, 3, " ");
        return s;
    };
    for (const auto& [id, text] : texts.items()) {
        const std::string t = text.get<std::string>();
        if (!hasStat(stats.value(id, nlohmann::json()), line.stat) || !lineMatches(line.values, t)) continue;
        const std::string tier = std::to_string(number(id) % 100);
        const auto row = std::find_if(rows.begin(), rows.end(), [&](const auto& r) { return joined(r.value("text", "")) == t && r.value("tier", "") == tier; });
        if (row == rows.end()) continue;
        return {{"family", familyKey(QString::fromStdString((*row).value("text", ""))).toStdString()}, {"tier", tier},
                {"values", hasRange(t) ? line.values : std::vector<double>{}}};
    }
    // A tier tlidb leaves out (memory_tiers_owner.json: T0 "+128% Critical Strike Rating", a revived memory's, the
    // owner's search 2026-12-06): a row whose roll fits, upgrading a line that gives the stat. Saved as the Hero tab
    // keeps it, under the family of the line it upgrades.
    for (const auto& o : data.crafting.value("memory_tiers_owner", nlohmann::json::object()).value(list, nlohmann::json::array())) {
        const std::string text = o.value("text", ""), upgrades = o.value("upgrades", text);
        if (!lineMatches(line.values, text)) continue;
        for (const auto& [id, t] : texts.items())
            if (t.get<std::string>() == joined(upgrades) && hasStat(stats.value(id, nlohmann::json()), line.stat))
                return {{"family", familyKey(QString::fromStdString(upgrades)).toStdString()}, {"tier", o.value("tier", "")},
                        {"values", hasRange(text) ? line.values : std::vector<double>{}}};
    }
    // A roll no tier holds today: an older memory's (the owner's Memories of Origin, +26% Spell Block Chance and +27%
    // Attack Block Chance between T1's 15-21 and T0's 30-33, 2026-12-06). The tier whose range is nearest, with the
    // roll as it is; "older" asks the caller for a check.
    static const std::regex kRange(R"(\((-?[0-9.]+)\s*(?:\xE2\x80\x93|-)\s*(-?[0-9.]+)\))");
    nlohmann::json nearest;
    double gap = 1e18;
    for (const auto& [id, text] : texts.items()) {
        const std::string t = text.get<std::string>();
        std::smatch m;
        if (line.values.empty() || !hasStat(stats.value(id, nlohmann::json()), line.stat) || !std::regex_search(t, m, kRange)) continue;
        const std::string tier = std::to_string(number(id) % 100);
        const auto row = std::find_if(rows.begin(), rows.end(), [&](const auto& r) { return joined(r.value("text", "")) == t && r.value("tier", "") == tier; });
        if (row == rows.end()) continue;
        const double lo = std::stod(m[1].str()), hi = std::stod(m[2].str()), v = line.values.front();
        const double d = v < lo ? lo - v : v > hi ? v - hi : 0;
        if (d < gap) {
            gap = d;
            nearest = {{"family", familyKey(QString::fromStdString((*row).value("text", ""))).toStdString()}, {"tier", tier},
                       {"values", line.values}, {"older", true}};
        }
    }
    return nearest;
}

// The talent ids (item_ids.json "talents", not core) of god `god`'s boards giving exactly the line's stats with its
// values in their text; first the god's own board's, then its four.
// A line's readings: as sent, then (a "a_b" line) all its numbers as stats with no value.
std::vector<PriceCheck::Line> readings(const PriceCheck::Line& line) {
    std::vector<PriceCheck::Line> out = {line};
    if (line.bare.size() > 1) {
        PriceCheck::Line bare = line;
        bare.stats = line.bare;
        bare.values.clear();
        out.push_back(bare);
    }
    return out;
}

std::vector<long long> talentsForAs(const PriceCheck::Line& line, long long god, const CraftData& data) {
    const nlohmann::json texts = data.itemIds.value("talents", nlohmann::json::object());
    const nlohmann::json stats = data.affixStats.value("talents", nlohmann::json::object());
    std::vector<long long> out;
    const std::set<long long> wanted(line.stats.begin(), line.stats.end());
    for (const auto& [id, t] : texts.items()) {
        const long long talent = number(id);
        if (talent / 10000000 != god || t.value("kind", "") == "core" || !stats.contains(id)) continue;
        std::set<long long> has;
        for (const auto& s : stats[id]) has.insert(s.get<long long>());
        if (has != wanted) continue;
        std::string text;
        for (const auto& m : t.value("mods", nlohmann::json::array())) text += (text.empty() ? "" : " | ") + m.get<std::string>();
        if (lineMatches(line.values, text)) out.push_back(talent);
    }
    return out;
}

std::vector<long long> talentsFor(const PriceCheck::Line& line, long long god, const CraftData& data) {
    for (const PriceCheck::Line& reading : readings(line))
        if (std::vector<long long> ids = talentsForAs(reading, god, data); !ids.empty()) return ids;
    return {};
}

}  // namespace

namespace {

// Whether every value is one of the text's numbers or inside one of its ranges; the values that fall in its ranges,
// one a range, in order (the rolls the Hero tab keeps).
bool revivalFits(const std::vector<double>& values, const std::string& text, std::vector<double>& rolls, std::size_t& count) {
    static const std::regex kRange(R"(\((-?[0-9.]+)\s*(?:\xE2\x80\x93|-)\s*(-?[0-9.]+)\))");
    static const std::regex kNumber(R"(-?[0-9]+(?:\.[0-9]+)?)");
    std::vector<std::pair<double, double>> ranges;
    for (auto it = std::sregex_iterator(text.begin(), text.end(), kRange); it != std::sregex_iterator(); ++it)
        ranges.emplace_back(std::stod((*it)[1].str()), std::stod((*it)[2].str()));
    const std::string plain = std::regex_replace(text, kRange, " ");
    std::vector<double> numbers;
    for (auto it = std::sregex_iterator(plain.begin(), plain.end(), kNumber); it != std::sregex_iterator(); ++it)
        numbers.push_back(std::abs(std::stod(it->str())));
    rolls.clear();
    count = ranges.size() + numbers.size();
    std::vector<bool> filled(ranges.size(), false);
    for (double v : values) {
        bool placed = false;
        for (std::size_t r = 0; r < ranges.size() && !placed; ++r) {
            const double lo = std::min(std::abs(ranges[r].first), std::abs(ranges[r].second));
            const double hi = std::max(std::abs(ranges[r].first), std::abs(ranges[r].second));
            if (!filled[r] && std::abs(v) >= lo - 1e-6 && std::abs(v) <= hi + 1e-6) placed = filled[r] = true;
        }
        if (!placed && std::none_of(numbers.begin(), numbers.end(), [&](double n) { return std::abs(n - std::abs(v)) < 1e-6; }))
            return false;
    }
    // The rolls in the ranges' order.
    for (std::size_t r = 0; r < ranges.size(); ++r)
        for (double v : values)
            if (filled[r] && std::abs(v) >= std::min(std::abs(ranges[r].first), std::abs(ranges[r].second)) - 1e-6 &&
                std::abs(v) <= std::max(std::abs(ranges[r].first), std::abs(ranges[r].second)) + 1e-6) {
                rolls.push_back(v);
                break;
            }
    return true;
}

// A memory's Revived Affix (part 50), as the log import keeps it: its line from crafting.json "memory_revival". The
// search names it by a stat tlidb and TLI Companion don't have, with its numbers ("6038069_d1_d2_d3_mt50": 2, 6, 4,
// "+2% Attack Speed ... up to 6 time(s) ... every 4 cast(s)"; "16227245_d1_d2_d3_0.5_5297541_d4_mt50": 10, 10, 1, 5,
// "Every 10 time(s) ... 1 stack(s) of Numbed ... 10 m ... | +(4–5)% Numbed Effect"; the owner's Memories of Origin,
// 2026-12-06), so it is the revival whose text holds them. Artificial Moon has no numbers and is sent as
// "_mt50_<id>_<rarity>_<type>_...": the Artificial Moons and Base Trait slots, on any memory (owner: any memory can
// have any of them). Null when none fits.
nlohmann::json memoryRevival(const PriceCheck& check, const CraftData& data, std::vector<std::string>& notes) {
    const nlohmann::json list = data.crafting.value("memory_revival", nlohmann::json::array());
    for (const auto& line : check.lines) {
        if (line.part != 50) continue;
        // The slot revivals: "_mt50_<id>_<rarity>_<memory type>_...": rarity 5 an Artificial Moon, 4 an Epic and 3 a
        // Rare Base Trait slot; type 1 Origin, 2 Discipline, 3 Progress (the owner's cards, 2026-12-06: 10042_5_1
        // Artificial Moon: Origin, 10044_5_3 Progress, 10035_4_2 the Epic Discipline slot; rarity 3 ASSUMED, unseen).
        // The slot's roll is not sent.
        if (line.bare.size() >= 3 && line.bare[1] >= 3 && line.bare[1] <= 5 && line.bare[2] >= 1 && line.bare[2] <= 3) {
            static const char* kTypes[] = {"Origin", "Discipline", "Progress"};
            const std::string type = kTypes[line.bare[2] - 1];
            std::string text;
            if (line.bare[1] == 5) {
                text = blendingLine(list, "Artificial Moon: " + type);
            } else {
                const std::string wanted = std::string("with a ") + (line.bare[1] == 4 ? "Epic" : "Rare") + " or lower " + type + " Memory";
                for (const auto& e : list)
                    if (const std::string t = e.is_string() ? e.get<std::string>() : e.value("text", "");
                        t.starts_with("Base Traits now have Base Trait slots") && t.find(wanted) != std::string::npos)
                        text = t;
                if (!text.empty()) notes.push_back("its Revived Affix's roll is not in the search; set it on the Hero tab");
            }
            if (text.empty()) continue;
            return {{"text", text}, {"values", nlohmann::json::array()}};
        }
        // By its stat (affix_stats.json "revival", TLI Companion's table): "5081773_mt50_10054_5_8003" is +1 Max Youga
        // Count in the Universe (the owner's Memory of Discipline, 2026-12-06).
        const nlohmann::json byStat = data.affixStats.value("revival", nlohmann::json::object());   // named: items() of a temporary dangles
        const nlohmann::json affixTexts = data.itemIds.value("affixes", nlohmann::json::object());
        for (const auto& [id, st] : byStat.items()) {
            if (!line.stat || !hasStat(st, line.stat)) continue;
            const std::string text = blendingLine(list, affixTexts.value(id, ""));
            std::vector<double> rolls;
            std::size_t count = 0;
            if (!text.empty()) {
                revivalFits(line.values, text, rolls, count);
                return {{"text", text}, {"values", rolls}};
            }
        }
        if (line.values.empty()) continue;
        // The tightest fit: the text with the fewest numbers (a long one such as Nourishing Spring Rain holds 10, 5 and
        // 1 among many); a tie gets a check.
        std::string best;
        std::vector<double> bestRolls;
        std::size_t bestCount = 0;
        bool tie = false;
        for (const auto& e : list) {
            const std::string text = e.is_string() ? e.get<std::string>() : e.value("text", "");
            std::vector<double> rolls;
            std::size_t count = 0;
            if (text == best || !revivalFits(line.values, text, rolls, count)) continue;   // a text listed twice is one
            if (best.empty() || count < bestCount) {
                best = text, bestRolls = rolls, bestCount = count, tie = false;
            } else if (count == bestCount) {
                tie = true;
            }
        }
        if (best.empty()) continue;
        if (tie) notes.push_back("its Revived Affix's numbers fit more than one revival; check which it has");
        return {{"text", best}, {"values", bestRolls}};
    }
    return nullptr;
}

// A memory's own Trait Level: +1 at levels 1, 30 and 50 (the Hero tab's rule).
int ownTraitLevel(int level) { return 1 + (level >= 30 ? 1 : 0) + (level >= 50 ? 1 : 0); }

// The "+2 to Hero Trait Level" Fixed Affix, whose stat no table of ours names: the panel's "Hero Memory Trait Level" row
// (key 43) counts it (FL4K's search showed >=4 on a memory with it, 2026-12-23; a memory's own levels end at 3). Its T0
// also gives +6% additional damage, which that row does not tell.
void addTraitLevelAffix(const PriceCheck& check, nlohmann::json& memory, std::vector<std::string>& notes) {
    static constexpr std::size_t kFixedCount[] = {0, 1, 1, 2, 2};   // by rarity, as the Hero tab's
    nlohmann::json& fixed = memory["fixed"];
    if (fixed.size() >= kFixedCount[std::clamp(memory["rarity"].get<int>(), 0, 4)]) return;
    if (!check.traitLevel) {
        notes.push_back("its Hero Memory Trait Level was not searched (tick it in the price check): a +2 to Hero Trait Level affix is only read from it");
        return;
    }
    if (check.traitLevel <= ownTraitLevel(memory["level"].get<int>())) return;
    fixed.push_back({{"family", familyKey("+2 to Hero Trait Level").toStdString()}, {"tier", "1"}, {"values", nlohmann::json::array()}});
    notes.push_back("its +2 to Hero Trait Level affix was read from its Trait Level, as T1; if its card also says +6% additional damage, set it to T0 on the Hero tab");
}

}  // namespace

nlohmann::json importMemoryCheck(const PriceCheck& check, const CraftData& data, std::vector<std::string>& notes) {
    const int type = static_cast<int>(check.base - 71001);
    if (type < 0 || type > 2) {
        notes.push_back("a Hero Memory the app doesn't know (game id " + std::to_string(check.base) + ")");
        return nullptr;
    }
    const std::string name = kMemoryNames[type];
    const nlohmann::json pools = data.crafting.value("hero_memories", nlohmann::json::object()).value(name, nlohmann::json::object());
    nlohmann::json memory = {{"rarity", 4}, {"level", kMemoryCap[4]}, {"base", 0}, {"fixed", nlohmann::json::array()},
                             {"random", nlohmann::json::array()}};
    // Fixed affixes are sent as "_mt32", random ones as "_mt33" (the owner's Epic Memory of Progress at Enhancement
    // Level 20, against its panel, 2026-12-06).
    MemoryNeeds needs;
    for (const auto& line : check.lines) {
        if (line.part != 32 && line.part != 33) continue;
        const bool fixed = line.part == 32;
        ++(fixed ? needs.fixed : needs.random);
        nlohmann::json row = memoryAffix(line, pools, data, fixed ? "Fixed Affix" : "Random Affix");
        const bool older = row.is_object() && row.value("older", false);
        if (older) {
            row.erase("older");
            const double v = row["values"].empty() ? 0 : row["values"][0].get<double>();
            notes.push_back(QString::fromStdString(row["family"].get<std::string>()).replace("#", QString::number(v)).toStdString() +
                            " is a roll no tier has today (an older memory?); kept as rolled, at T" + row["tier"].get<std::string>());
        }
        if (row.is_null()) {
            notes.push_back(std::string("a ") + (fixed ? "fixed" : "random") + " affix (stat " + std::to_string(line.stat) +
                            ") no " + name + " rolls was left out");
            continue;
        }
        // A revival can lift an affix past its memory's own best tier, and an older roll's tier is only the nearest.
        if (!older && !check.revived) needs.bestTier = std::min(needs.bestTier, std::stoi(row["tier"].get<std::string>()));
        memory[fixed ? "fixed" : "random"].push_back(row);
    }
    if (check.traitLevel > 3) ++needs.fixed;   // the +2 to Hero Trait Level affix (addTraitLevelAffix)
    bool based = false;
    for (const auto& line : check.lines) {
        if (line.part != 31) continue;
        const int base = memoryBase(line.stat, type, data.affixStats.value("memory_base", nlohmann::json::object()));
        const nlohmann::json bases = pools.value("Base Stats", nlohmann::json::array());
        if (base < 0 || base >= static_cast<int>(bases.size()) || line.values.empty()) {
            notes.push_back("its base stat (stat " + std::to_string(line.stat) + ") is not one a " + name + " has; set it by hand");
            continue;
        }
        // The search sends a revived base stat's plain value: the owner's Ultimate Memory of Progress at 50, Base Stats
        // Revived YES, sent 30, its card +48% (2026-12-06). The boosted value is tried after it.
        std::vector<std::string> found;
        auto [rarity, level] = memoryRarity(check, bases[base].value("text", ""), line.values.front(), needs, found, false);
        if (check.baseRevived && !found.empty()) {
            std::vector<std::string> boostedNotes;
            const auto boosted = memoryRarity(check, bases[base].value("text", ""), line.values.front(), needs, boostedNotes, true);
            if (boostedNotes.size() < found.size()) {
                std::tie(rarity, level) = boosted;
                found = boostedNotes;
            }
        }
        notes.insert(notes.end(), found.begin(), found.end());
        memory.update({{"base", base}, {"rarity", rarity}, {"level", level}});
        if (check.baseRevived) memory["base_boost"] = true;
        based = true;
    }
    const nlohmann::json revival = memoryRevival(check, data, notes);
    if (check.revived && revival.is_null())
        notes.push_back("it is revived, but its Revived Affix was not read (tick it in the price check): set it on the Hero tab");
    if (!based) notes.push_back("its base stat was not searched (tick it in the price check); set it by hand");
    addTraitLevelAffix(check, memory, notes);
    // The panel leaves rows unticked, affixes too: say so when the memory has room for more than was searched (a low one
    // can really have fewer).
    const int rarity = memory["rarity"].get<int>();
    if (std::max(needs.fixed, static_cast<int>(memory["fixed"].size())) < kMemoryAffixes[rarity] ||
        needs.random < randomAffixes(rarity, memory["level"].get<int>()))
        notes.push_back("it may have affixes that were not searched: only the lines ticked in the price check are read, so tick them all and search again");
    nlohmann::json entry = {{"name", name}, {"lines", nlohmann::json::array()},
                            {"trait_level_bonus", ownTraitLevel(memory["level"].get<int>())}, {"memory", memory}};
    if (!revival.is_null()) entry["revival"] = revival;
    return entry;
}

namespace {

// A legendary slate's talent: the first talent id (item_ids.json "talents", any board) giving exactly the line's stats
// with its values in its text; core talents only when `core`. Null when none.
const nlohmann::json* anyTalentAs(const PriceCheck::Line& line, const CraftData& data, const nlohmann::json& texts, bool core);

// A core talent comes on the last row (key 49), or on any row of a Pedigree of Gods with two (the owner's, 2026-12-06:
// Three Birds with One Stone on key 5, Gale on 49): one with no other talent fitting.
const nlohmann::json* anyTalent(const PriceCheck::Line& line, const CraftData& data, const nlohmann::json& texts) {
    for (bool core : {line.part == 49, true})
        for (const PriceCheck::Line& reading : readings(line))
            if (const nlohmann::json* t = anyTalentAs(reading, data, texts, core)) return t;
    return nullptr;
}

const nlohmann::json* anyTalentAs(const PriceCheck::Line& line, const CraftData& data, const nlohmann::json& texts, bool core) {
    const nlohmann::json& stats = data.affixStats.contains("talents") ? data.affixStats["talents"] : texts;
    const std::set<long long> wanted(line.stats.begin(), line.stats.end());
    for (const auto& [id, t] : texts.items()) {
        if ((t.value("kind", "") == "core" && !core) || !stats.contains(id)) continue;
        std::set<long long> has;
        for (const auto& s : stats[id]) has.insert(s.get<long long>());
        if (has != wanted) continue;
        std::string text;
        for (const auto& m : t.value("mods", nlohmann::json::array())) text += (text.empty() ? "" : " | ") + m.get<std::string>();
        if (lineMatches(line.values, text)) return &t;
    }
    return nullptr;
}

// The slates that copy (the owner's Sparks of Moth Fire and When Sparks Set the Prairie Ablaze searches, 2026-12-06:
// typ3 82, key 16 the slate, key 25 its side as the log import reads InfluenceId: Sparks 1001 above, 1002 left, 1003
// below, 1004 right; Space Rift 7001 left, 7002 right). Null for another slate.
nlohmann::json copyingSlateCheck(const PriceCheck& check, std::vector<std::string>& notes) {
    const long long id = check.legendary, side = check.influence;
    std::string type, shape = "1x1", picked;
    if (id == 1001) {
        type = "Sparks of Moth Fire";
        picked = side == 1001 ? "Up" : side == 1002 ? "Left" : side == 1003 ? "Down" : side == 1004 ? "Right" : "";
        if (picked.empty()) notes.push_back("its side (" + std::to_string(side) + ") is not known; up for now, set it on the Slates tab");
        if (picked.empty()) picked = "Up";
    } else if (id == 1012) {
        type = "When Sparks Set the Prairie Ablaze", picked = "All";
    } else if (id == 1009) {
        type = shape = "Space Rift";
        picked = side == 7002 ? "RiftRight" : "RiftLeft";
        if (side != 7001 && side != 7002) notes.push_back("its side (" + std::to_string(side) + ") is not known; left for now, set it on the Slates tab");
    } else if (id == 1011) {
        type = shape = "Residence of Stars", picked = "Residence";
    } else {
        return nullptr;
    }
    return {{"name", type}, {"kind", "sparks"}, {"slate", type}, {"side", picked}, {"shape", shape}, {"rotation", 0},
            {"flip", false}, {"lines", nlohmann::json::array()}};
}

// Fallen Starlight (1003), A Corner of Divinity (1005) and Pedigree of Gods (1010), as the log import makes them (the
// owner's searches, 2026-12-06: typ3 82, key 16 the slate, key 1 its level, its talents on key 5 and the last on 49).
nlohmann::json namedSlateCheck(const PriceCheck& check, const CraftData& data, std::vector<std::string>& notes) {
    if (nlohmann::json copying = copyingSlateCheck(check, notes); !copying.is_null()) return copying;
    const std::string type = check.legendary == 1003 ? "Fallen Starlight" : check.legendary == 1005 ? "A Corner of Divinity"
                           : check.legendary == 1010 ? "Pedigree of Gods" : "";
    if (type.empty()) {
        notes.push_back("a legendary slate the app doesn't know (game id " + std::to_string(check.legendary) + ")");
        return nullptr;
    }
    const nlohmann::json texts = data.itemIds.value("talents", nlohmann::json::object());
    nlohmann::json mods = nlohmann::json::array(), cores = nlohmann::json::array(), lines = nlohmann::json::array();
    for (const auto& line : check.lines) {
        const nlohmann::json* t = anyTalent(line, data, texts);
        if (!t) {
            notes.push_back("a talent (stat " + std::to_string(line.stat) + ") no board has was left out");
            continue;
        }
        if (t->value("kind", "") == "core") {
            cores.push_back(t->value("name", ""));
            continue;
        }
        std::string text;
        for (const auto& m : t->value("mods", nlohmann::json::array())) text += (text.empty() ? "" : " | ") + m.get<std::string>();
        const std::string board = t->value("board", "");
        if (std::string pooled = slatePoolText(data.slates, board, text); !pooled.empty()) text = pooled;
        mods.push_back({{"god", board}, {"kind", t->value("kind", "micro")}, {"text", text}, {"name", ""}});
        for (const QString& l : QString::fromStdString(text).split(" | ")) lines.push_back(l.toStdString());
    }
    nlohmann::json slate = {{"name", type == "Fallen Starlight" && check.level ? type + " (Lv" + std::to_string(check.level) + ")" : type},
                            {"kind", "legendary"}, {"slate", type}, {"side", ""}, {"shape", type}, {"rotation", 0},
                            {"flip", false}, {"mods", mods}, {"lines", lines}};
    if (!cores.empty()) {
        slate["core_count"] = cores.size();
        slate["core_talents"] = cores;
    }
    return slate;
}

}  // namespace

namespace {

// Nether King's Divinity (typ3 169; the owner's three, 2026-12-06): key 4 its Divinity (394004 Judgment, 394005
// Contamination, 394006 Banishment, as the log import), key 25 a Banishment's effect, and its talents: a Nether King
// talent (item_ids.json "slate_talents") or a board's, each by its stats and values. Its last three are the Brands,
// the rest (1 or 2) Fixed (ASSUMED: the owner's builds' Nether King slates all have 3 Brands).
nlohmann::json netherKingCheck(const PriceCheck& check, const CraftData& data, std::vector<std::string>& notes) {
    const std::string divinity = check.base == 394005 ? "Contamination" : check.base == 394006 ? "Banishment" : "Judgment";
    const nlohmann::json nk = data.itemIds.value("slate_talents", nlohmann::json::object());
    const nlohmann::json texts = data.itemIds.value("talents", nlohmann::json::object());
    const nlohmann::json stats = data.affixStats.value("talents", nlohmann::json::object());
    std::vector<std::string> found;
    for (const auto& line : check.lines) {
        std::string text;
        for (const PriceCheck::Line& reading : readings(line)) {
            const std::set<long long> wanted(reading.stats.begin(), reading.stats.end());
            for (const auto& [id, t] : nk.items()) {
                if (!stats.contains(id) || !text.empty()) continue;
                std::set<long long> has;
                for (const auto& s : stats[id]) has.insert(s.get<long long>());
                if (has == wanted && lineMatches(reading.values, t.get<std::string>())) text = t.get<std::string>();
            }
        }
        if (text.empty())
            if (const nlohmann::json* t = anyTalent(line, data, texts)) {
                for (const auto& m : t->value("mods", nlohmann::json::array())) text += (text.empty() ? "" : " | ") + m.get<std::string>();
                if (std::string pooled = slatePoolText(data.slates, t->value("board", ""), text); !pooled.empty()) text = pooled;
            }
        if (text.empty()) notes.push_back("a talent (stat " + std::to_string(line.stat) + ") no Nether King's Divinity rolls was left out");
        else found.push_back(text);
    }
    nlohmann::json fixed = nlohmann::json::array(), branded = nlohmann::json::array();
    for (std::size_t i = 0; i < found.size(); ++i) (i + 3 < found.size() ? fixed : branded).push_back(found[i]);
    nlohmann::json slate = {{"name", "Nether King's Divinity"}, {"kind", "netherking"}, {"slate", "Nether King's Divinity"},
                            {"shape", "Nether King"}, {"divinity", divinity}, {"rotation", 0}, {"fixed", fixed}, {"branded", branded}};
    if (divinity == "Banishment") {
        const std::string effect = banishmentEffect(check.influence);
        if (!effect.empty()) slate["effect"] = effect;
        else notes.push_back("its Banishment effect (" + std::to_string(check.influence) + ") is not known; set it on the Slates tab");
    }
    return slate;
}

}  // namespace

nlohmann::json importSlateCheck(const PriceCheck& check, const CraftData& data, std::vector<std::string>& notes) {
    if (check.base >= 394004 && check.base <= 394006) return netherKingCheck(check, data, notes);
    if (check.legendary) return namedSlateCheck(check, data, notes);
    // The god: the one whose boards have a talent for most lines (a god slate rolls its god's five boards).
    const nlohmann::json texts = data.itemIds.value("talents", nlohmann::json::object());
    long long god = 0;
    std::size_t best = 0;
    for (long long g = 1; g <= 9; ++g) {
        std::size_t found = 0;
        for (const auto& line : check.lines)
            if (!talentsFor(line, g, data).empty()) ++found;
        if (found > best) best = found, god = g;
    }
    std::string godName;
    for (const auto& [id, t] : texts.items())
        if (number(id) / 1000000 == god * 10 && godName.empty()) godName = t.value("board", "");
    if (!god || godName.empty()) {
        notes.push_back("no god's slate talents fit this price check");
        return nullptr;
    }
    nlohmann::json fixed = nlohmann::json::array(), branded = nlohmann::json::array(), lines = nlohmann::json::array();
    for (const auto& line : check.lines) {
        const std::vector<long long> ids = talentsFor(line, god, data);
        if (ids.empty()) {
            notes.push_back("a talent (stat " + std::to_string(line.stat) + ") no " + godName + " slate rolls was left out");
            continue;
        }
        const nlohmann::json& t = texts[std::to_string(ids.front())];
        std::string text;
        for (const auto& m : t.value("mods", nlohmann::json::array())) text += (text.empty() ? "" : " | ") + m.get<std::string>();
        if (std::string pooled = slatePoolText(data.slates, t.value("board", ""), text); !pooled.empty()) text = pooled;
        // The panel lists the two Fixed Talent Nodes first, then the Brands (ASSUMED from the owner's one slate).
        (fixed.size() < 2 ? fixed : branded).push_back(text);
        for (const QString& l : QString::fromStdString(text).split(" | ")) lines.push_back(l.toStdString());
    }
    notes.push_back("the price check has no shape: an L for now, set its shape on the Slates tab");
    return {{"name", godName + "'s Divinity (L)"}, {"kind", "god"}, {"god", godName}, {"shape", "L"}, {"rotation", 0},
            {"flip", false}, {"fixed", fixed}, {"branded", branded}, {"lines", lines}};
}

nlohmann::json importTartarusCheck(const PriceCheck& check, const CraftData& data, std::vector<std::string>& notes) {
    const long long id = check.skill ? check.skill : check.base;
    const nlohmann::json pools = data.followers.value("mods", nlohmann::json::object());
    std::string name;
    nlohmann::json pool;
    for (const auto& [n, p] : pools.items())
        if (p.value("id", 0LL) == id) name = n, pool = p;
    if (name.empty()) {
        notes.push_back("a Tartarus skill the app doesn't know (game id " + std::to_string(id) + ")");
        return nullptr;
    }
    // The follower's letter (see the header): a ULT letter by its tlidb id (followers.json "game_id"), else 396RNN, a
    // letter of rarity R and type NN; key 67 picks between letters that differ only in their slots (two Normal ones).
    const nlohmann::json* letter = nullptr;
    static const nlohmann::json kNone = nlohmann::json::array();
    const nlohmann::json& letters = data.followers.contains("letters") ? data.followers["letters"] : kNone;   // the picks point into it
    if (check.skill) {
        for (const auto& l : letters)
            if (l.value("rarity", "") == "ULT" && l.value("game_id", 0LL) == check.base) letter = &l;
        const long long rarity = check.base / 100 % 10, type = check.base % 100;
        static const char* kTypes[] = {"Lone Wolf", "Mammoth", "Witch Rat", "Lion Queen"};
        static const char* kRarities[] = {"", "Normal", "Magic", "Rare", "Legendary"};
        if (!letter && check.base / 1000 == 396 && rarity >= 1 && rarity <= 4 && type >= 0 && type <= 3)
            for (const auto& l : letters)
                if (l.value("type", "") == kTypes[type] && l.value("rarity", "") == kRarities[rarity] &&
                    (!letter || l.value("slots", 0) == check.skillSlots))
                    letter = &l;
    }
    if (check.skill && !letter)
        notes.push_back("a follower (game id " + std::to_string(check.base) + ") the app can't name yet: only its Initial Skill " +
                        name + " and its supports were read");
    const nlohmann::json stats = data.affixStats.value("follower", nlohmann::json::object());
    // A mod of the skill's pool giving the line's stat: its random supports drop from "drop", a tempered one from "temper".
    auto modOf = [&](const char* list, long long stat) -> std::string {
        for (const auto& m : pool.value(list, nlohmann::json::array()))
            if (hasStat(stats.value(std::to_string(m.value("id", 0LL)), nlohmann::json()), stat)) return m.value("name", "");
        return {};
    };
    nlohmann::json supports = nlohmann::json::array();
    std::string tempered;
    for (const auto& line : check.lines) {
        if (std::string mod = modOf("drop", line.stat); !mod.empty() && supports.size() < 2) {
            supports.push_back(mod);
        } else if (std::string temper = modOf("temper", line.stat); !temper.empty() && tempered.empty()) {
            tempered = temper;
        } else {
            notes.push_back("a mod (stat " + std::to_string(line.stat) + ") " + name + " doesn't take was left out");
        }
    }
    nlohmann::json entry = {{"name", name}, {"supports", supports}};
    if (!tempered.empty()) entry["tempered"] = tempered;
    if (!letter) return entry;
    return {{"name", letter->value("title", "")},
            {"letter", {{"title", letter->value("title", "")}, {"rarity", letter->value("rarity", "")}, {"slots", letter->value("slots", 0)}}},
            {"innate", entry}};
}

}  // namespace gamelog
