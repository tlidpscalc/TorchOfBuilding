#include "NameIds.h"

#include <algorithm>
#include <cstdlib>
#include <set>

namespace nameids {

namespace {

constexpr const char* kField = "name_ids";
constexpr const char* kSeason = "season";

// A member of an object, or null.
template <class Json>
Json* at(Json* j, const char* key) {
    if (!j || !j->is_object()) return nullptr;
    const auto it = j->find(key);
    return it == j->end() ? nullptr : &*it;
}

// Gives each entry of a list or object to `use`.
template <class Json, class Use>
void each(Json* list, Use use) {
    if (list && (list->is_array() || list->is_object()))
        for (auto& entry : *list) use(&entry);
}

template <class Json, class Name>
void skillNames(Json* skills, Name name) {
    name("skills", at(skills, "main"));
    name("skills", at(skills, "merged"));
    for (const char* kind : {"active", "passive"})
        each(at(skills, kind), [&](Json* skill) {
            name("skills", at(skill, "name"));
            name("legendaries", at(skill, "granted_by"));
            each(at(skill, "supports"), [&](Json* support) { name("skills", at(support, "name")); });
        });
}

template <class Json, class Name>
void traitNames(Json* traits, Name name) {
    name("trees", at(traits, "tree"));
    name("traits", at(traits, "extra_pick"));
    for (const char* picks : {"picks", "picks_b"}) each(at(traits, picks), [&](Json* pick) { name("traits", pick); });
    each(at(traits, "nodes"), [&](Json* node) { name("traits", at(node, "name")); });
    each(at(traits, "skill_slots"), [&](Json* support) { name("skills", at(support, "name")); });
}

template <class Json, class Name>
void itemNames(Json* item, Name name) {
    name("legendaries", at(item, "name"));   // one or the other: no legendary has a base's name
    name("bases", at(item, "name"));
    each(at(item, "blend_core"), [&](Json* core) { name("cores", core); });
    Json* craft = at(item, "craft");
    name("bases", at(craft, "base"));
    name("legendaries", at(at(craft, "legendary"), "name"));
    name("legendaries", at(at(craft, "organ"), "legendary"));
}

// Every name in one loadout's parts (or a build's own fields) that has an id: `use(kind, the text)`.
template <class Json, class Use>
void namesIn(Json& parts, Use use) {
    auto name = [&](const char* kind, Json* text) {
        if (text && text->is_string() && !text->template get_ref<const std::string&>().empty()) use(kind, *text);
    };
    skillNames(at(&parts, "skills"), name);
    traitNames(at(&parts, "traits"), name);
    each(at(&parts, "talents"), [&](Json* page) {
        name("boards", at(page, "board"));
        each(at(page, "core"), [&](Json* core) { name("cores", core); });
        name("cores", at(at(page, "prism"), "core"));
    });
    each(at(&parts, "pactspirits"), [&](Json* pact) {
        name("pactspirits", at(pact, "name"));
        each(at(pact, "fates"), [&](Json* fate) { name("fates", at(fate, "name")); });
        each(at(at(pact, "undetermined"), "slots"), [&](Json* fate) { name("fates", at(fate, "name")); });
    });
    each(at(&parts, "slates"), [&](Json* slate) {
        each(at(slate, "core_talents"), [&](Json* core) { name("cores", core); });
    });
    for (const char* list : {"items", "inventory"}) each(at(&parts, list), [&](Json* item) { itemNames(item, name); });
}

// The build's own fields, then the other loadouts'.
template <class Json, class Use>
void eachParts(Json& build, Use use) {
    use(build);
    each(at(at(&build, "loadouts"), "list"), [&](Json* loadout) {
        if (Json* parts = at(loadout, "parts"); parts && parts->is_object()) use(*parts);
    });
}

long long lookUp(const Table& table, const std::string& kind, const std::string& name) {
    const auto names = table.find(kind);
    if (names == table.end()) return 0;
    const auto it = names->second.find(name);
    return it == names->second.end() ? 0 : it->second;
}

} // namespace

Table readTable(const nlohmann::json& ids) {
    Table out;
    if (!ids.is_object()) return out;
    for (const auto& [kind, names] : ids.items())
        if (names.is_object())
            for (const auto& [name, id] : names.items()) {
                if (id.is_number_integer()) {
                    out[kind][name] = id.get<long long>();
                } else if (id.is_string()) {
                    const std::string& digits = id.get_ref<const std::string&>();
                    if (!digits.empty() && digits.size() < 18 && digits.find_first_not_of("0123456789") == std::string::npos) out[kind][name] = std::stoll(digits);
                }
            }
    return out;
}

std::string seasonOf(const nlohmann::json& skills) {
    int newest = 0;
    each(&skills, [&](const nlohmann::json* card) {
        const nlohmann::json* season = at(card, "season");   // tlidb's "SS14Season"
        if (!season || !season->is_string()) return;
        const std::string& text = season->get_ref<const std::string&>();
        if (text.starts_with("SS")) newest = std::max(newest, std::atoi(text.c_str() + 2));
    });
    return newest ? "SS" + std::to_string(newest) : std::string();
}

bool sameButSeason(nlohmann::json a, nlohmann::json b) {
    for (nlohmann::json* build : {&a, &b})
        if (build->is_object()) build->erase(kSeason);
    return a == b;
}

Names::Names(Table current, const nlohmann::json& known, std::string season) : current_(std::move(current)), known_(readTable(known)), season_(std::move(season)) {
    for (const auto& [kind, names] : current_) {
        std::set<long long> several;
        for (const auto& [name, id] : names)
            if (!byId_[kind].emplace(id, name).second) several.insert(id);
        for (const long long id : several) byId_[kind].erase(id);
    }
}

long long Names::idOf(const std::string& kind, const std::string& name) const { return lookUp(current_, kind, name); }

const std::string* Names::nameOf(const std::string& kind, long long id) const {
    const auto names = byId_.find(kind);
    if (names == byId_.end()) return nullptr;
    const auto it = names->second.find(id);
    return it == names->second.end() ? nullptr : &it->second;
}

nlohmann::json Names::withIds(const nlohmann::json& build) const {
    if (!build.is_object()) return build;
    nlohmann::json out = build;
    const auto kept = build.find(kField);
    const Table unsettled = kept == build.end() ? Table() : readTable(*kept);
    nlohmann::json ids = nlohmann::json::object();
    eachParts(build, [&](const nlohmann::json& parts) {
        namesIn(parts, [&](const char* kind, const nlohmann::json& text) {
            const std::string& name = text.get_ref<const std::string&>();
            long long id = idOf(kind, name);
            if (!id) id = lookUp(unsettled, kind, name);
            if (id) ids[kind][name] = id;
        });
    });
    out.erase(kField);
    if (!ids.empty()) out[kField] = std::move(ids);
    if (!season_.empty()) out[kSeason] = season_;
    return out;
}

std::vector<std::pair<std::string, std::string>> Names::update(nlohmann::json& build) const {
    std::vector<std::pair<std::string, std::string>> renamed;
    if (!build.is_object()) return renamed;
    // An older app keeps a field it does not know with each loadout, so the table may be in any of them.
    Table ids;
    eachParts(build, [&](nlohmann::json& parts) {
        parts.erase(kSeason);
        const auto field = parts.find(kField);
        if (field == parts.end()) return;
        for (auto& [kind, names] : readTable(*field)) ids[kind].merge(names);
        parts.erase(field);
    });
    nlohmann::json unsettled = nlohmann::json::object();
    std::set<std::pair<std::string, std::string>> seen;
    eachParts(build, [&](nlohmann::json& parts) {
        namesIn(parts, [&](const char* kind, nlohmann::json& text) {
            const std::string name = text.get<std::string>();
            if (idOf(kind, name)) return;
            const long long carried = lookUp(ids, kind, name), id = carried ? carried : lookUp(known_, kind, name);
            if (!id) return;
            const std::string* now = nameOf(kind, id);
            if (!now) {
                if (carried) unsettled[kind][name] = carried;
                return;
            }
            text = *now;
            if (seen.insert({kind, name}).second) renamed.emplace_back(name, *now);
        });
    });
    if (!unsettled.empty()) build[kField] = std::move(unsettled);
    return renamed;
}

} // namespace nameids
