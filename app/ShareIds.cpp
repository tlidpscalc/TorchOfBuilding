#include "ShareIds.h"

#include "tob/GameData.h"
#include "tob/Talents.h"

#include <fstream>
#include <regex>

namespace shareids {

namespace {

nlohmann::json readJson(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in) return nlohmann::json();
    try {
        return nlohmann::json::parse(in);
    } catch (const std::exception&) {
        return nlohmann::json();
    }
}

// A line as the id tables and the build both write it, with what differs between them taken out: spacing, the slate
// pool's "(Max Active Divinity: 1)" and a Hero Trait's "Source: ..." (as the game-log import compares them).
std::string flat(std::string s) {
    for (const char* tail : {"(Max Active Divinity", "Source:"})
        for (std::size_t at; (at = s.find(tail)) != std::string::npos;) {
            const std::size_t bar = s.find(" | ", at);
            s.erase(at, bar == std::string::npos ? std::string::npos : bar - at);
        }
    std::string out;
    for (char c : s)
        if (c != ' ' && c != '\t') out += c;
    return out;
}

std::string joined(const nlohmann::json& lines, const char* sep = " | ") {
    std::string out;
    for (const auto& l : lines)
        if (l.is_string()) out += (out.empty() ? "" : sep) + l.get<std::string>();
    return out;
}

// A member by reference (an empty object when missing): a range-for over value(...).items() would iterate a
// temporary that is gone before the loop runs.
const nlohmann::json& member(const nlohmann::json& j, const char* key) {
    static const nlohmann::json kEmpty = nlohmann::json::object();
    if (!j.is_object()) return kEmpty;
    const auto it = j.find(key);
    return it != j.end() && it->is_object() ? *it : kEmpty;
}

// Whether an item's line is a table line with its rolls in: each "(lo–hi)" range of the table's text matches a number
// within it (either order, for negative ranges), everything else must match as written; spacing is ignored (tlidb
// writes "Blessing . Stacks").
bool lineFits(const std::string& table, const std::string& line) {
    static const std::regex kRange("\\((-?[\\d.]+)\\s*\xE2\x80\x93\\s*(-?[\\d.]+)\\)");   // "(lo–hi)", an en dash
    std::string pattern = "^";
    std::vector<std::pair<double, double>> ranges;
    auto literal = [&](const std::string& s) {
        for (char ch : s) {
            if (ch == ' ' || ch == '\t') continue;
            if (std::string("\\^$.|?*+()[]{}").find(ch) != std::string::npos) pattern += '\\';
            pattern += ch;
        }
    };
    std::size_t at = 0;
    for (auto it = std::sregex_iterator(table.begin(), table.end(), kRange); it != std::sregex_iterator(); ++it) {
        literal(table.substr(at, static_cast<std::size_t>(it->position()) - at));
        pattern += "(-?[\\d.]+)";
        const double a = std::stod((*it)[1].str()), b = std::stod((*it)[2].str());
        ranges.push_back({std::min(a, b), std::max(a, b)});
        at = static_cast<std::size_t>(it->position() + it->length());
    }
    literal(table.substr(at));
    pattern += "$";
    std::string bare;
    for (char ch : line)
        if (ch != ' ' && ch != '\t') bare += ch;
    std::smatch m;
    try {
        if (!std::regex_match(bare, m, std::regex(pattern))) return false;
    } catch (const std::exception&) {
        return false;
    }
    for (std::size_t i = 0; i < ranges.size(); ++i) {
        const double v = std::stod(m[i + 1].str());
        if (v < ranges[i].first - 1e-9 || v > ranges[i].second + 1e-9) return false;
    }
    return true;
}

// The one id a list holds, or null when it holds none or several.
nlohmann::json only(const std::vector<long long>* ids) {
    if (!ids || ids->size() != 1) return nullptr;
    return ids->front();
}

template <class Map, class Key>
nlohmann::json idOf(const Map& map, const Key& key) {
    const auto it = map.find(key);
    return it == map.end() ? nlohmann::json(nullptr) : nlohmann::json(it->second);
}

long long toId(const std::string& s) {
    try {
        return std::stoll(s);
    } catch (const std::exception&) {
        return 0;
    }
}

// A board's game id (the game log's career id) from its place in talent_boards.json: the six gods 1-6, then each
// god's four professions god * 10 + 1..4 (app/GameLog.cpp boardOf; checked against tlidb's talent ids, 2026-12-06).
long long careerOf(std::size_t index) {
    return index < 6 ? static_cast<long long>(index) + 1
                     : static_cast<long long>((index - 6) / 4 + 1) * 10 + static_cast<long long>((index - 6) % 4) + 1;
}

} // namespace

IdIndex::IdIndex(const tob::GameData& data, const std::filesystem::path& jsonDir) : data_(data) {
    nlohmann::json itemIds = readJson(jsonDir / "item_ids.json");
    if (itemIds.is_object()) itemIds["heroes"] = readJson(jsonDir / "hero_ids_owner.json").value("heroes", nlohmann::json::object());
    const nlohmann::json pacts = readJson(jsonDir / "pactspirit_ids_owner.json");
    index(itemIds, pacts.is_object() ? pacts.value("servants", nlohmann::json::object()) : nlohmann::json::object(),
          readJson(jsonDir / "fates.json"));
}

IdIndex::IdIndex(const tob::GameData& data, const nlohmann::json& itemIds, const nlohmann::json& servants,
                 const nlohmann::json& fates)
    : data_(data) {
    index(itemIds, servants, fates);
}

void IdIndex::index(const nlohmann::json& itemIds, const nlohmann::json& servants, const nlohmann::json& fates) {
    const nlohmann::json none = nlohmann::json::object();
    const nlohmann::json& ids = itemIds.is_object() ? itemIds : none;
    for (const auto& [id, tree] : member(ids, "heroes").items())
        if (tree.is_string()) heroByTree_[tree.get<std::string>()] = toId(id);
    if (servants.is_object())
        for (const auto& [id, name] : servants.items())
            if (name.is_string()) servantByName_[name.get<std::string>()] = toId(id);
    for (const auto& [id, leg] : member(ids, "legendaries").items())
        if (leg.is_object()) {
            legendaryByName_[leg.value("name", "")] = toId(id);
            if (leg.contains("base") && leg["base"].is_string()) legendaryBase_[leg.value("name", "")] = toId(leg["base"].get<std::string>());
            for (const auto& [line, text] : member(leg, "lines").items())
                if (text.is_string()) legendaryLines_[leg.value("name", "")].push_back({toId(line), text.get<std::string>()});
        }
    for (const auto& [id, base] : member(ids, "bases").items())
        if (base.is_object()) baseByName_[base.value("name", "")] = toId(id);

    // Boards: slug -> career id, a god's boards by the god's name (for a god slate's talents).
    std::map<std::string, std::string> nameOfSlug;
    if (data_.boards.is_array())
        for (std::size_t i = 0; i < data_.boards.size(); ++i) {
            const nlohmann::json& b = data_.boards[i];
            boardId_[b.value("slug", "")] = careerOf(i);
            nameOfSlug[b.value("slug", "")] = b.value("name", "");
            const std::size_t god = i < 6 ? i : (i - 6) / 4;
            if (god < 6 && god < data_.boards.size()) boardsOfGod_[data_.boards[god].value("name", "")].push_back(b.value("name", ""));
        }
    for (const auto& [id, t] : member(ids, "talents").items()) {
        if (!t.is_object()) continue;
        const long long tid = toId(id);
        const std::string slug = t.value("slug", "");
        if (t.value("kind", "") == "core") {
            coreByName_[{slug, t.value("name", "")}] = tid;
            coreAnywhere_[t.value("name", "")].push_back(tid);
            continue;
        }
        talentByCell_[{slug, {{t.value("col", -1), t.value("row", -1)}, t.value("prophecy", false)}}] = tid;
        talentByText_[{t.value("board", ""), flat(joined(t.value("mods", nlohmann::json::array())))}].push_back(tid);
    }
    for (const auto& [id, text] : member(ids, "slate_talents").items())
        if (text.is_string()) netherKingByText_[flat(text.get<std::string>())].push_back(toId(id));

    // Fates: a fate's name -> its lines (fates.json) -> the id whose text they are.
    std::map<std::string, std::vector<long long>> byText;
    for (const auto& [id, text] : member(ids, "fates").items())
        if (text.is_string()) byText[flat(text.get<std::string>())].push_back(toId(id));
    if (fates.is_array())
        for (const auto& f : fates) {
            const nlohmann::json lines = f.value("lines", nlohmann::json::array());
            for (const std::string& key : {flat(joined(lines)), flat(joined(lines, " "))})
                if (const auto it = byText.find(key); it != byText.end()) {
                    fateByText_[f.value("name", "")] = it->second;
                    break;
                }
        }
}

nameids::Table IdIndex::nameTable() const {
    nameids::Table out;
    auto add = [&](const char* kind, const std::string& name, long long id) {
        if (!name.empty() && id > 0) out[kind][name] = id;
    };
    auto addCards = [&](const char* kind, const nlohmann::json& cards) {
        for (const auto& card : cards)
            if (card.is_object() && card.contains("id") && card["id"].is_number_integer()) add(kind, card.value("name", ""), card["id"].get<long long>());
    };
    addCards("skills", data_.skills);
    for (const auto& tree : data_.traits)
        if (tree.is_object() && tree.contains("nodes")) addCards("traits", tree["nodes"]);
    for (const auto& [kind, names] : {std::pair{"trees", &heroByTree_}, std::pair{"boards", &boardId_}, std::pair{"pactspirits", &servantByName_},
                                      std::pair{"legendaries", &legendaryByName_}, std::pair{"bases", &baseByName_}})
        for (const auto& [name, id] : *names) add(kind, name, id);
    for (const auto& [name, ids] : coreAnywhere_)
        if (ids.size() == 1) add("cores", name, ids.front());
    for (const auto& [name, ids] : fateByText_)
        if (ids.size() == 1) add("fates", name, ids.front());
    return out;
}

nlohmann::json IdIndex::boardTalent(const std::vector<std::string>& boards, const std::string& text) const {
    std::vector<long long> found;
    const std::string key = flat(text);
    for (const std::string& board : boards)
        if (const auto it = talentByText_.find({board, key}); it != talentByText_.end())
            found.insert(found.end(), it->second.begin(), it->second.end());
    return only(&found);
}

nlohmann::json IdIndex::loadoutIds(const nlohmann::json& build) const {
    nlohmann::json out = nlohmann::json::object();
    const nlohmann::json traits = build.value("traits", nlohmann::json::object());
    if (traits.is_object()) out["hero"] = idOf(heroByTree_, traits.value("tree", ""));
    out["traits"] = traitIds(build);
    out["skills"] = skillIds(build);
    out["pactspirits"] = pactIds(build);
    out["talents"] = talentIds(build);
    out["slates"] = slateIds(build);
    out["items"] = itemIdsOf(build);
    return out;
}

// Each trait in traits.nodes, in its order: its id in the hero's tree.
nlohmann::json IdIndex::traitIds(const nlohmann::json& build) const {
    nlohmann::json out = nlohmann::json::array();
    const nlohmann::json traits = build.value("traits", nlohmann::json::object());
    if (!traits.is_object()) return out;
    const nlohmann::json* tree = data_.traitTree(traits.value("tree", ""));
    for (const auto& n : traits.value("nodes", nlohmann::json::array())) {
        nlohmann::json id = nullptr;
        if (tree && n.is_object())
            for (const auto& t : tree->value("nodes", nlohmann::json::array()))
                if (t.value("name", "") == n.value("name", "") && t.contains("id")) id = t["id"];
        out.push_back(id);
    }
    return out;
}

// Each skill slot as the build has it: null for an empty slot, else the skill's id and its supports' ids.
nlohmann::json IdIndex::skillIds(const nlohmann::json& build) const {
    auto idOfSkill = [&](const nlohmann::json& s) -> nlohmann::json {
        if (!s.is_object()) return nullptr;
        const nlohmann::json* card = data_.skill(s.value("name", ""));
        return card && card->contains("id") && (*card)["id"].is_number() ? (*card)["id"] : nlohmann::json(nullptr);
    };
    nlohmann::json out = nlohmann::json::object();
    const nlohmann::json skills = build.value("skills", nlohmann::json::object());
    if (!skills.is_object()) return out;
    for (const char* kind : {"active", "passive"}) {
        nlohmann::json list = nlohmann::json::array();
        for (const auto& s : skills.value(kind, nlohmann::json::array())) {
            if (!s.is_object()) {
                list.push_back(nullptr);
                continue;
            }
            nlohmann::json supports = nlohmann::json::array();
            for (const auto& sup : s.value("supports", nlohmann::json::array())) supports.push_back(idOfSkill(sup));
            list.push_back({{"id", idOfSkill(s)}, {"supports", supports}});
        }
        out[kind] = list;
    }
    return out;
}

// Each Pactspirit slot: null when empty, else its id and its Fates' ids by point.
nlohmann::json IdIndex::pactIds(const nlohmann::json& build) const {
    nlohmann::json out = nlohmann::json::array();
    for (const auto& p : build.value("pactspirits", nlohmann::json::array())) {
        if (!p.is_object()) {
            out.push_back(nullptr);
            continue;
        }
        nlohmann::json fates = nlohmann::json::object();
        for (const auto& [point, fate] : member(p, "fates").items())
            if (fate.is_object()) {
                const auto it = fateByText_.find(fate.value("name", ""));
                fates[point] = only(it == fateByText_.end() ? nullptr : &it->second);
            }
        out.push_back({{"id", idOf(servantByName_, p.value("name", ""))}, {"fates", fates}});
    }
    return out;
}

// Each talent page: its board's id, the chosen core talents' ids and each allocated talent as [column, row, id]. The
// prism's and the Inverse Image's own cells hold no talent, and a cell the Inverse Image mirrors shows another cell's
// talent, so those are left out. With Prophecy of Revelation the fourth page's Legendary Medium talents are their
// Prophecy versions, which have ids of their own (as the engine reads them: load/Talents.cpp).
nlohmann::json IdIndex::talentIds(const nlohmann::json& build) const {
    nlohmann::json out = nlohmann::json::array();
    bool revelation = false;
    const nlohmann::json traits = build.value("traits", nlohmann::json::object());
    if (traits.is_object())
        for (const auto& n : traits.value("nodes", nlohmann::json::array()))
            revelation = revelation || (n.is_object() && n.value("name", "") == "Prophecy of Revelation");
    const nlohmann::json pages = build.value("talents", nlohmann::json::array());
    for (std::size_t index = 0; index < pages.size(); ++index) {
        const nlohmann::json& page = pages[index];
        if (!page.is_object() || page.value("board", "").empty()) {
            out.push_back(nullptr);
            continue;
        }
        const std::string slug = page.value("board", "");
        const auto prism = tob::prismSlot(page), inverse = tob::inverseSlot(page);
        nlohmann::json cores = nlohmann::json::array(), nodes = nlohmann::json::array();
        for (const auto& c : page.value("core", nlohmann::json::array()))
            if (c.is_string()) cores.push_back(idOf(coreByName_, std::pair{slug, c.get<std::string>()}));
        for (const auto& n : page.value("nodes", nlohmann::json::array())) {
            if (!n.is_array() || n.size() < 3 || !n[0].is_number() || !n[1].is_number() || !n[2].is_number() || n[2].get<double>() <= 0)
                continue;
            const tob::Cell cell{n[0].get<int>(), n[1].get<int>()};
            if (cell == prism || cell == inverse || tob::inverseSource(page, cell)) continue;
            nlohmann::json id = nullptr;
            if (revelation && index == 3) id = idOf(talentByCell_, std::pair{slug, std::pair{cell, true}});
            if (id.is_null()) id = idOf(talentByCell_, std::pair{slug, std::pair{cell, false}});
            nodes.push_back({cell.first, cell.second, id});
        }
        out.push_back({{"board", idOf(boardId_, slug)}, {"core", cores}, {"nodes", nodes}});
    }
    return out;
}

// Each slate, in the build's order: its talents' ids. A god slate and the Nether King's Divinity list their fixed
// talents, then their branded ones; a legendary slate its talents ("mods"), then a Pedigree of Gods' core talents.
// A Sparks slate copies its neighbours' and has none of its own (null).
nlohmann::json IdIndex::slateIds(const nlohmann::json& build) const {
    nlohmann::json out = nlohmann::json::array();
    for (const auto& s : build.value("slates", nlohmann::json::array())) {
        if (!s.is_object()) {
            out.push_back(nullptr);
            continue;
        }
        const std::string kind = s.value("kind", "");
        nlohmann::json talents = nlohmann::json::array();
        if (kind == "god" || kind == "netherking") {
            const auto it = boardsOfGod_.find(s.value("god", ""));
            for (const char* part : {"fixed", "branded"})
                for (const auto& t : s.value(part, nlohmann::json::array())) {
                    const std::string text = t.is_string() ? t.get<std::string>() : "";
                    nlohmann::json id = nullptr;
                    if (kind == "netherking") {
                        const auto nk = netherKingByText_.find(flat(text));
                        id = nk != netherKingByText_.end() ? only(&nk->second) : nlohmann::json(nullptr);
                        if (id.is_null()) {   // lower rarities roll talent board talents (GameLog.cpp)
                            std::vector<std::string> all;
                            for (const auto& [god, boards] : boardsOfGod_) all.insert(all.end(), boards.begin(), boards.end());
                            id = boardTalent(all, text);
                        }
                    } else if (it != boardsOfGod_.end()) {
                        id = boardTalent(it->second, text);
                    }
                    talents.push_back(id);
                }
        } else if (kind == "legendary") {
            for (const auto& m : s.value("mods", nlohmann::json::array()))
                talents.push_back(m.is_object() ? boardTalent({m.value("god", "")}, m.value("text", "")) : nlohmann::json(nullptr));
            for (const auto& c : s.value("core_talents", nlohmann::json::array())) {
                const auto it = c.is_string() ? coreAnywhere_.find(c.get<std::string>()) : coreAnywhere_.end();
                talents.push_back(only(it == coreAnywhere_.end() ? nullptr : &it->second));
            }
        } else {
            out.push_back(nullptr);
            continue;
        }
        out.push_back({{"talents", talents}});
    }
    return out;
}

// Each worn item: its slot, its base's id and, for a legendary, the legendary's id.
nlohmann::json IdIndex::itemIdsOf(const nlohmann::json& build) const {
    nlohmann::json out = nlohmann::json::array();
    for (const auto& item : build.value("items", nlohmann::json::array())) {
        if (!item.is_object()) continue;
        const nlohmann::json craft = item.value("craft", nlohmann::json::object());
        std::string legendary, base;
        if (craft.is_object()) {
            if (craft.contains("legendary") && craft["legendary"].is_object()) legendary = craft["legendary"].value("name", "");
            if (craft.contains("base") && craft["base"].is_string()) base = craft["base"].get<std::string>();
        }
        const std::string name = item.value("name", "");
        if (legendary.empty() && legendaryByName_.contains(name)) legendary = name;
        if (base.empty() && baseByName_.contains(name)) base = name;
        nlohmann::json baseId = base.empty() ? nlohmann::json(nullptr) : idOf(baseByName_, base);
        if (baseId.is_null() && !legendary.empty()) baseId = idOf(legendaryBase_, legendary);   // tlidb's legendary page
        nlohmann::json entry = {{"slot", item.value("slot", "")},
                                {"base", baseId},
                                {"legendary", legendary.empty() ? nlohmann::json(nullptr) : idOf(legendaryByName_, legendary)}};
        // A crafted or Vorax affix's id is its family x 100 + its tier, 80 for T0+ (the game-log import reads it back
        // the same way: GameLog.cpp affixRow; tlidb's ids follow it for 9,718 of its 9,731 gear affix rows).
        if (craft.is_object())
            for (const char* side : {"prefixes", "suffixes"}) {
                if (!craft.contains(side) || !craft[side].is_array()) continue;
                nlohmann::json ids = nlohmann::json::array();
                for (const auto& a : craft[side]) {
                    const std::string tier = a.is_object() ? a.value("tier", "") : "";
                    const bool known = a.is_object() && a.contains("family") && a["family"].is_number_integer() &&
                                       (tier == "0+" || (!tier.empty() && tier.find_first_not_of("0123456789") == std::string::npos));
                    ids.push_back(known ? nlohmann::json(a["family"].get<long long>() * 100 + (tier == "0+" ? 80 : std::stoll(tier)))
                                        : nlohmann::json(nullptr));
                }
                entry[side] = ids;
            }
        // A legendary's lines, one id per line of the item as worn: the one line of tlidb's legendary page the text
        // and rolls fit, null when none or several do (a random line tlidb gives no id for, a lower tier).
        if (const auto lines = legendaryLines_.find(legendary); lines != legendaryLines_.end()) {
            nlohmann::json ids = nlohmann::json::array();
            for (const auto& l : item.value("lines", nlohmann::json::array())) {
                std::vector<long long> found;
                if (l.is_string())
                    for (const auto& [id, text] : lines->second)
                        if (lineFits(text, l.get<std::string>())) found.push_back(id);
                ids.push_back(only(&found));
            }
            entry["lines"] = ids;
        }
        if (itemSections) {
            entry["sections"] = itemSections(item);
            for (auto& s : entry["sections"])
                if (s.is_object()) s.erase("side");   // a graft's, for the Upgrades tab: not in the shared format
        }
        out.push_back(std::move(entry));
    }
    return out;
}

} // namespace shareids
