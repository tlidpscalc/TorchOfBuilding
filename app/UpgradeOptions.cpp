#include "UpgradeOptions.h"

#include "tob/Build.h"
#include "tob/GameData.h"
#include "tob/Loadouts.h"
#include "tob/ModParser.h"
#include "tob/Upgrades.h"

#include <QRegularExpression>

#include <algorithm>
#include <limits>

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

int rankOf(const nlohmann::json& row) {
    const std::string tier = row.value("tier", "");
    return tier == "0+" ? -1 : std::atoi(tier.c_str());
}

// A line of the game data at these rolls, one entry per modifier ("a | b" is two).
std::vector<std::string> linesOf(const QString& text, const std::vector<double>& rolls) {
    std::vector<std::string> out;
    for (const QString& part : RollEditor::resolve(text, rolls).split(" | "))
        if (!part.trimmed().isEmpty()) out.push_back(part.trimmed().toStdString());
    return out;
}

QString shown(const std::vector<std::string>& lines) {
    QStringList out;
    for (const std::string& l : lines) out << qs(l);
    return out.join(", ");
}

// Whether the calculation reads any of them: an affix it does not is not worth a run.
bool read(const std::vector<std::string>& lines) {
    return std::ranges::any_of(lines, [](const std::string& l) {
        const tob::ParseResult r = tob::parseModLine(l, "Upgrade");
        return r.ok && !r.inert;
    });
}

bool isWeapon(const std::string& slot) { return slot == "Main Hand" || slot == "Off Hand"; }

const char* poolOf(const std::string& side) { return side == "prefix" ? "prefixes" : "suffixes"; }

// The section a line of a crafted item is in, in the order the Crafter writes them.
int orderOf(const std::string& section) {
    static const std::vector<std::string> kOrder = {"base", "base_affix", "prefix", "suffix", "blending", "tower", "graft"};
    return static_cast<int>(std::ranges::find(kOrder, section) - kOrder.begin());
}

const nlohmann::json& arrayOf(const nlohmann::json& j, const char* key) {
    static const nlohmann::json none = nlohmann::json::array();
    if (!j.is_object()) return none;
    const auto it = j.find(key);
    return it != j.end() && it->is_array() ? *it : none;
}

std::string libraryOf(const nlohmann::json& type, const std::string& side, long long family) {
    for (const auto& r : arrayOf(type, poolOf(side)))
        if (r.value("family", 0LL) == family) return r.value("library", "");
    return {};
}

// The Energy the support slots cost: each skill pays for every slot up to its last one with a support.
double slotEnergy(const nlohmann::json& skills) {
    double spent = 0.0;
    for (const auto& [kind, cost] : {std::pair{"active", tob::kActiveSupportSlotEnergy}, std::pair{"passive", tob::kPassiveSupportSlotEnergy}})
        for (const auto& skill : arrayOf(skills, kind)) {
            if (!skill.is_object()) continue;
            const nlohmann::json& list = arrayOf(skill, "supports");
            int last = -1;
            for (int i = 0; i < static_cast<int>(list.size()) && i < 5; ++i)
                if (list[static_cast<std::size_t>(i)].is_object()) last = i;
            for (int i = 0; i <= last; ++i) spent += cost[i];
        }
    return spent;
}

} // namespace

UpgradeOptions::Parts UpgradeOptions::parts(const nlohmann::json& build, const std::set<std::string>& kept) {
    Parts out;
    for (const auto& item : arrayOf(build, "items")) {
        const std::string slot = item.value("slot", ""), name = item.value("name", "");
        out.push_back({slot, qs(slot) + (name.empty() ? QString() : ": " + qs(name))});
    }
    const nlohmann::json skills = build.value("skills", nlohmann::json::object());
    const std::string main = skills.value("main", "");
    for (const char* kind : {"active", "passive"}) {
        const nlohmann::json& list = arrayOf(skills, kind);
        bool mainSeen = false;
        for (std::size_t i = 0; i < list.size(); ++i) {
            if (!list[i].is_object()) continue;
            const std::string name = list[i].value("name", "");
            const bool isMain = std::string(kind) == "active" && !mainSeen && name == main;
            mainSeen = mainSeen || isMain;
            if (isMain || list[i].value("full_dps", false))
                out.push_back({std::string(kind) + "|" + std::to_string(i), "Supports of " + qs(name)});
        }
    }
    addMoreParts(build, kept, out);
    return out;
}

UpgradeOptions::UpgradeOptions(const CraftData& data, const tob::GameData& game, const nlohmann::json& build,
                               const Supports& supports, const std::set<std::string>& kept)
    : data_(data), game_(game), skills_(game.skills), build_(build) {
    for (const char* key : {"inventory", "loadouts", "notes", "dummy_tests"}) build_.erase(key);
    for (const auto& item : arrayOf(build_, "items")) {
        const nlohmann::json craft = item.value("craft", nlohmann::json::object());
        // Which line is which affix, for the items whose affixes can change (addAffixes).
        const bool craftable = craft.value("kind", "") != "legendary" && craft.value("corrosion", "none") == "none" &&
                               !kept.contains(kNoAffixes) && !kept.contains(item.value("slot", ""));
        Worn w{item, craftable ? craftLineSections(data_, item) : nlohmann::json(), typeOf(item)};
        if (craft.value("kind", "") == "legendary")
            wornLegendaries_.insert(craft.value("legendary", nlohmann::json::object()).value("name", ""));
        worn_[item.value("slot", "")] = std::move(w);
    }
    keepResistances_ = kept.contains(kResistanceAffixes);
    for (const auto& [slot, w] : worn_) {
        if (kept.contains(slot)) continue;
        if (!kept.contains(kNoAffixes)) addAffixes(slot, w);
        if (!kept.contains(kNoLegendaries)) addLegendaries(slot, &w);
    }
    for (const char* slot : {"Helmet", "Chest", "Gloves", "Boots", "Belt", "Amulet", "Ring 1", "Ring 2"})
        if (!worn_.contains(slot) && !kept.contains(kNoLegendaries)) addLegendaries(slot, nullptr);
    dropUnread(0);
    for (const auto& [part, name] : parts(build_, kept))
        if (const auto bar = part.find('|'); (part.starts_with("active|") || part.starts_with("passive|")) && !kept.contains(part) && !kept.contains(kNoSupports))
            addSupports(part.substr(0, bar), std::stoi(part.substr(bar + 1)), supports);
    // Energy still free for opening sockets; a build already over it opens none that cost any.
    if (std::ranges::any_of(changes_, [](const UpgradeChange& c) { return c.kind == UpgradeChange::Kind::Support && c.from.isEmpty(); })) {
        const auto config = tob::loadBuild(game_, build_).config;
        energyLeft_ = std::max(0.0, config.var("energy").value_or(0.0) - config.var("energy spent").value_or(0.0));
    }
    const std::size_t first = changes_.size();
    addMore(kept);
    dropUnread(first);
}

void UpgradeOptions::dropUnread(std::size_t from) {
    // Not lines for the parser, but they count: a trait level, and what raises a branch's Micro Fates.
    const auto counts = [](const std::string& l) {
        return l.find("to Hero Trait Level") != std::string::npos || l.find("for the effects of Micro Fates") != std::string::npos;
    };
    changes_.erase(std::remove_if(changes_.begin() + static_cast<std::ptrdiff_t>(from), changes_.end(),
                                  [&](const UpgradeChange& c) { return !read(c.lines) && std::ranges::none_of(c.lines, counts); }),
                   changes_.end());
}

// The gear type of an item: its own, or the one whose page lists its legendary.
const nlohmann::json* UpgradeOptions::typeOf(const nlohmann::json& item) const {
    const nlohmann::json craft = item.value("craft", nlohmann::json::object());
    const std::string kind = craft.value("kind", "");
    if (kind == "legendary") {
        const std::string name = craft.value("legendary", nlohmann::json::object()).value("name", "");
        if (!data_.legendaries.contains(name)) return nullptr;
        const std::string slug = data_.legendaries[name].value("slug", "");
        for (const auto& type : data_.gearTypes)
            if (const auto& slugs = arrayOf(type, "legendaries"); std::ranges::find(slugs, nlohmann::json(slug)) != slugs.end()) return &type;
        return nullptr;
    }
    const nlohmann::json& pool = kind == "vorax" ? data_.vorax : data_.gearTypes;
    const std::string type = craft.value("type", "");
    return pool.contains(type) ? &pool[type] : nullptr;
}

void UpgradeOptions::addAffixes(const std::string& slot, const Worn& worn) {
    const nlohmann::json craft = worn.item.value("craft", nlohmann::json::object());
    if (craft.value("kind", "") == "legendary") return;
    if (craft.value("corrosion", "none") != "none") {
        corroded_ << qs(slot);
        return;
    }
    if (!worn.type || !worn.sections.is_array()) {
        unread_ << qs(slot);
        return;
    }
    const int ilvl = craft.value("ilvl", 100);
    const std::string base = craft.value("base", "");
    const bool twoHanded = std::ranges::any_of(arrayOf(*worn.type, "bases"), [&](const nlohmann::json& b) {
        return b.value("name", "") == base && qs(b.value("category", "")).contains("two", Qt::CaseInsensitive);
    });
    for (const std::string side : {"prefix", "suffix"}) {
        std::map<long long, std::vector<const nlohmann::json*>> families;   // best tier first
        for (const auto& r : arrayOf(*worn.type, poolOf(side))) families[r.value("family", 0LL)].push_back(&r);
        const nlohmann::json& now = arrayOf(craft, poolOf(side));
        std::set<long long> used;
        for (const auto& a : now) used.insert(a.value("family", 0LL));
        std::map<std::string, int> rivals;   // the affixes of each library a try could give at T1
        for (const auto& [family, rows] : families)
            for (const nlohmann::json* r : rows)
                if (!used.contains(family) && r->value("tier", "") == "1" && r->value("level", 0) <= ilvl) ++rivals[r->value("library", "")];
        std::set<int> grafts;   // a Vorax limb's: each takes one of the side's three places
        for (const auto& s : worn.sections)
            if (s.value("section", "") == "graft" && s.value("side", "") == side) grafts.insert(s.value("at", 0));
        const int places = std::max(static_cast<int>(now.size()), 3 - static_cast<int>(grafts.size()));
        for (int at = 0; at < std::min(3, places); ++at) {
            const nlohmann::json old = at < static_cast<int>(now.size()) ? now[static_cast<std::size_t>(at)] : nlohmann::json::object();
            if (at > static_cast<int>(now.size())) break;   // empty places fill in order: one more a set
            std::vector<std::string> from;
            const nlohmann::json& lines = arrayOf(worn.item, "lines");
            for (std::size_t i = 0; i < lines.size() && i < worn.sections.size(); ++i)
                if (worn.sections[i].value("section", "") == side && worn.sections[i].value("at", -1) == at) from.push_back(lines[i].get<std::string>());
            if (keepResistances_ && std::ranges::any_of(from, [](const std::string& l) {
                    return l.find("Resistance") != std::string::npos && l.find("Penetration") == std::string::npos;
                }))
                continue;
            for (auto& [family, rows] : families) {
                const bool same = family == old.value("family", 0LL);
                if (used.contains(family) && !same) continue;
                std::ranges::stable_sort(rows, {}, [](const nlohmann::json* r) { return rankOf(*r); });
                auto row = std::ranges::find_if(rows, [&](const nlohmann::json* r) {
                    return rankOf(*r) >= 1 && r->value("level", 0) <= ilvl && r->value("crafted", true);
                });
                if (row == rows.end()) continue;
                const std::string tier = (*row)->value("tier", "");
                if (same && rankOf(**row) >= rankOf(old)) continue;
                const QString text = qs((*row)->value("text", ""));
                UpgradeChange c;
                c.where = QString("%1, %2 %3").arg(qs(slot), qs(side)).arg(at + 1);
                c.from = shown(from);
                const std::vector<double> rolls = RollEditor::newRolls(text);
                c.lines = linesOf(text, rolls);
                c.to = QString("%1 (T%2)").arg(shown(c.lines), qs((*row)->value("tier", "")));
                c.place = qs(slot) + " " + qs(side) + ", T" + qs(tier);
                c.title = shown(c.lines);
                c.slot = slot;
                c.side = side;
                c.at = at;
                c.library = (*row)->value("library", "");
                if (craft.value("kind", "") == "crafted")
                    c.craft = CraftJob{c.library, std::atoi(tier.c_str()), rivals[c.library], ilvl, twoHanded};
                c.entry = {{"family", family}, {"tier", tier}, {"upgrade", 0}, {"values", rolls}};
                changes_.push_back(std::move(c));
            }
        }
    }
}

namespace {

// A legendary's random lines in the Crafter's order (CraftDialog::fillLegendaryLines): the group of each.
std::vector<std::string> randomGroups(const nlohmann::json& legendary) {
    const nlohmann::json variants = legendary.value("variants", nlohmann::json::object());
    std::vector<std::string> groups;
    for (const auto& g : arrayOf(legendary, "random_order"))
        if (g.is_string() && variants.contains(g.get<std::string>())) groups.push_back(g.get<std::string>());
    if (groups.empty())
        for (auto it = variants.begin(); it != variants.end(); ++it)
            if (!it.key().empty() && it.key()[0] == '<' && !it.key().ends_with(" Corroded")) groups.push_back(it.key());
    return groups;
}

// Which option each random line rolls, for every version tried: all of them with one random line; with more, the first
// free ones and then each line's others in turn.
std::vector<std::vector<int>> randomPicks(const nlohmann::json& legendary, const std::vector<std::string>& groups) {
    const nlohmann::json variants = legendary.value("variants", nlohmann::json::object());
    const auto text = [&](std::size_t g, int o) { return variants[groups[g]][static_cast<std::size_t>(o)].get<std::string>(); };
    const auto count = [&](std::size_t g) { return static_cast<int>(variants[groups[g]].size()); };
    std::vector<int> first;
    for (std::size_t g = 0; g < groups.size(); ++g) {
        if (count(g) == 0) return {};
        int pick = 0;
        for (int o = 0; o < count(g); ++o) {
            bool held = false;
            for (std::size_t h = 0; h < g; ++h) held = held || text(h, first[h]) == text(g, o);
            if (!held) {
                pick = o;
                break;
            }
        }
        first.push_back(pick);
    }
    std::vector<std::vector<int>> out = {first};
    for (std::size_t g = 0; g < groups.size(); ++g)
        for (int o = 0; o < count(g); ++o) {
            bool held = o == first[g] || text(g, o) == text(g, first[g]);   // or the same line, corroding to another
            for (std::size_t h = 0; h < groups.size(); ++h) held = held || (h != g && text(h, first[h]) == text(g, o));
            if (held) continue;
            out.push_back(first);
            out.back()[g] = o;
        }
    return out;
}

// The legendary as the Crafter makes a new one, uncorroded, with these random lines.
nlohmann::json legendaryItem(const nlohmann::json& legendary, const std::vector<std::string>& groups, const std::vector<int>& picks) {
    const nlohmann::json variants = legendary.value("variants", nlohmann::json::object());
    const nlohmann::json randomAt = legendary.value("random_at", nlohmann::json::object());
    nlohmann::json lines = nlohmann::json::array(), rolled = nlohmann::json::array(), choices = nlohmann::json::array();
    const auto put = [&lines](const QString& text, const std::vector<double>& rolls) {
        for (std::string& l : linesOf(text, rolls)) lines.push_back(std::move(l));
    };
    for (const auto& l : arrayOf(legendary, "implicit")) {
        const QString text = qs(l.get<std::string>());
        put(text, RollEditor::newRolls(text));
    }
    struct Random {
        int at;
        std::size_t group;
    };
    std::vector<Random> order;
    for (std::size_t g = 0; g < groups.size(); ++g) order.push_back({randomAt.value(groups[g], 0), g});
    std::ranges::stable_sort(order, {}, &Random::at);
    std::size_t next = 0;
    const auto random = [&](int upTo) {
        for (; next < order.size() && order[next].at <= upTo; ++next) {
            const std::size_t g = order[next].group;
            const QString text = qs(variants[groups[g]][static_cast<std::size_t>(picks[g])].get<std::string>());
            const std::vector<double> rolls = RollEditor::newRolls(text);
            put(text, rolls);
            choices.push_back({{"group", groups[g]}, {"index", picks[g]}, {"option", text.toStdString()}, {"corroded", false}, {"values", rolls}});
        }
    };
    const nlohmann::json& fixed = arrayOf(legendary, "lines");
    for (std::size_t i = 0; i < fixed.size(); ++i) {
        random(static_cast<int>(i));
        const QString text = qs(fixed[i].value("text", ""));
        const std::vector<double> rolls = RollEditor::newRolls(text);
        put(text, rolls);
        rolled.push_back({{"corroded", false}, {"values", rolls}});
    }
    random(std::numeric_limits<int>::max());
    const std::string name = legendary.value("name", "");
    nlohmann::json craft = {{"kind", "legendary"}, {"corrosion", "none"}, {"legendary", {{"name", name}, {"lines", rolled}}}};
    if (!choices.empty()) craft["legendary"]["choices"] = choices;
    return {{"name", name}, {"craft", craft}, {"lines", lines}};
}

// The legendaries whose base asks for more than this character level: item_ids.json names each one's base and
// gear_types.json gives the base's level. One whose base or level is not known is not among them.
std::set<std::string> aboveLevel(const CraftData& data, int level) {
    std::set<std::string> out;
    const auto ids = data.itemIds.find("legendaries"), bases = data.itemIds.find("bases");
    if (ids == data.itemIds.end() || bases == data.itemIds.end()) return out;
    for (const auto& legendary : *ids) {
        const auto id = legendary.find("base");
        if (id == legendary.end() || !id->is_string()) continue;
        const auto base = bases->find(id->get<std::string>());
        if (base == bases->end()) continue;
        const auto type = data.gearTypes.find(base->value("type", ""));
        if (type == data.gearTypes.end()) continue;
        for (const auto& b : arrayOf(*type, "bases"))
            if (b.value("name", "") == base->value("name", "") && b.value("level", 0) > level) out.insert(legendary.value("name", ""));
    }
    return out;
}

} // namespace

void UpgradeOptions::addLegendaries(const std::string& slot, const Worn* worn) {
    const auto replacesMain = [](const nlohmann::json& lines) {
        return std::ranges::any_of(lines, [](const nlohmann::json& l) {
            return (l.is_string() ? l.get<std::string>() : l.value("text", "")).find("Replaces the Main Skill") != std::string::npos;
        });
    };
    if (worn && replacesMain(arrayOf(worn->item, "lines"))) return;
    if (isWeapon(slot) && (!worn || !worn->type)) return;
    const QString want = slot.starts_with("Ring") ? QString("Ring") : qs(slot);
    std::set<std::string> slugs;
    for (auto it = data_.gearTypes.begin(); it != data_.gearTypes.end(); ++it)
        if (isWeapon(slot) ? &*it == worn->type : craftSlotForType(qs(it.key()), *it) == want)
            for (const auto& s : arrayOf(*it, "legendaries")) slugs.insert(s.get<std::string>());
    const std::set<std::string> tooHigh = aboveLevel(data_, build_.value("character_level", 100));   // no level: 100
    for (const auto& legendary : data_.legendaries) {
        if (!slugs.contains(legendary.value("slug", "")) || wornLegendaries_.contains(legendary.value("name", ""))) continue;
        if (tooHigh.contains(legendary.value("name", ""))) continue;
        if (replacesMain(arrayOf(legendary, "lines"))) continue;
        const std::vector<std::string> groups = randomGroups(legendary);
        for (const std::vector<int>& picks : randomPicks(legendary, groups)) {
            UpgradeChange c;
            c.kind = UpgradeChange::Kind::Legendary;
            c.entry = legendaryItem(legendary, groups, picks);
            c.entry["slot"] = isWeapon(slot) ? slot : want.toStdString();
            if (worn) {
                if (worn->item.contains("energy")) c.entry["energy"] = worn->item["energy"];
                const nlohmann::json craft = worn->item.value("craft", nlohmann::json::object());
                if (craft.contains("blending")) {
                    c.entry["craft"]["blending"] = craft["blending"];
                    for (std::string& l : linesOf(qs(craft["blending"].value("text", "")), craft["blending"].value("values", std::vector<double>())))
                        c.entry["lines"].push_back(std::move(l));
                }
                c.from = qs(worn->item.value("name", ""));
            }
            for (const auto& l : c.entry["lines"]) c.lines.push_back(l.get<std::string>());
            c.where = qs(slot);
            c.slot = slot;
            c.to = qs(legendary.value("name", ""));
            QStringList rolled;
            for (std::size_t g = 0; g < groups.size(); ++g) {
                const nlohmann::json& options = legendary["variants"][groups[g]];
                if (std::ranges::all_of(options, [&](const auto& o) { return o == options[0]; })) continue;   // nothing to choose
                const QString text = qs(legendary["variants"][groups[g]][static_cast<std::size_t>(picks[g])].get<std::string>());
                rolled << shown(linesOf(text, RollEditor::newRolls(text)));
            }
            c.place = qs(slot);
            c.title = c.to;
            c.detail = rolled.join("; ");
            if (!rolled.isEmpty()) c.to += " (" + rolled.join("; ") + ")";
            changes_.push_back(std::move(c));
        }
    }
}

void UpgradeOptions::addSupports(const std::string& kind, int index, const Supports& supports) {
    if (!supports) return;
    const nlohmann::json& skill = build_["skills"][kind][static_cast<std::size_t>(index)];
    const nlohmann::json& list = arrayOf(skill, "supports");
    for (int at = 0; at < 5; ++at)   // empty sockets too; the callback says which are open
        for (nlohmann::json& entry : supports(kind, index, at)) {
            UpgradeChange c;
            c.kind = UpgradeChange::Kind::Support;
            c.where = QString("%1, support %2").arg(qs(skill.value("name", ""))).arg(at + 1);
            if (at < static_cast<int>(list.size()) && list[static_cast<std::size_t>(at)].is_object())
                c.from = qs(list[static_cast<std::size_t>(at)].value("name", ""));
            c.to = c.title = qs(entry.value("name", ""));
            c.place = "Support of " + qs(skill.value("name", ""));
            c.entry = std::move(entry);
            c.skillKind = kind;
            c.skill = index;
            c.at = at;
            changes_.push_back(std::move(c));
        }
}

const nlohmann::json* UpgradeOptions::wornItem(const std::string& slot) const {
    const auto it = worn_.find(slot);
    return it == worn_.end() ? nullptr : &it->second.item;
}

std::vector<tob::UpgradeOption> UpgradeOptions::searchOptions() {
    morePlaces_.clear();
    static const QRegularExpression number("[\\d.]+");
    std::vector<tob::UpgradeOption> out;
    for (const UpgradeChange& c : changes_) {
        tob::UpgradeOption o;
        if (c.kind == UpgradeChange::Kind::Affix) {
            o.place = c.slot + "|" + c.side + "|" + std::to_string(c.at);
            o.what = shown(c.lines).remove(number).toStdString();   // the same stat on a ring and a helmet, whatever its size
            o.lines = c.lines;
        } else if (c.kind == UpgradeChange::Kind::Legendary) {
            o.place = c.slot;
            o.what = c.entry.value("name", "");
            o.big = true;
        } else if (c.kind != UpgradeChange::Kind::Support) {
            const std::string at = std::to_string(c.at), entry = c.entry.is_string() ? c.entry.get<std::string>() : std::string();
            switch (c.kind) {
            case UpgradeChange::Kind::Memory:
                o.place = "memory|" + std::to_string(c.skill) + "|" + c.side + "|" + at;
                o.what = "memory|" + shown(c.lines).remove(number).toStdString();
                o.group = 1;
                break;
            case UpgradeChange::Kind::Fate:
                o.place = "fate";
                for (int s : c.spots) o.place += "|" + std::to_string(s);
                o.what = "fate|" + c.entry.value("name", "");
                o.group = 2;
                break;
            case UpgradeChange::Kind::Pact:
                o.place = "pact|" + at;
                o.what = "pact|" + entry;
                o.group = 2;
                break;
            case UpgradeChange::Kind::Core:
                o.place = "core|" + at + "|" + std::to_string(c.skill);
                o.what = "core|" + entry;
                o.group = 3;
                break;
            default:
                o.place = "talents|" + at;
                o.what = "talents|" + c.entry.value("board", "");
                o.group = 3;
            }
            o.big = c.kind == UpgradeChange::Kind::Pact || c.kind == UpgradeChange::Kind::Talents;
            if (!o.big) o.lines = c.lines;
        } else {
            o.place = c.skillKind + "|" + std::to_string(c.skill) + "|" + std::to_string(c.at);
            o.what = c.skillKind + "|" + std::to_string(c.skill) + "|" + c.entry.value("name", "");
            o.big = true;
        }
        if (o.group > 0) morePlaces_.try_emplace(o.place, static_cast<int>(out.size()));
        out.push_back(std::move(o));
    }
    return out;
}

// The worn item with these affixes, its craft block and its lines; nullopt when the game does not allow them together:
// one affix of a kind, at most two Advanced and two Ultimate (or as many as it has now).
std::optional<nlohmann::json> UpgradeOptions::itemWith(const Worn& worn, const std::vector<const UpgradeChange*>& affixes) const {
    nlohmann::json item = worn.item;
    nlohmann::json& craft = item["craft"];
    const auto count = [&](const nlohmann::json& of, const char* library) {
        int n = 0;
        for (const std::string side : {"prefix", "suffix"})
            for (const auto& a : arrayOf(of, poolOf(side))) n += libraryOf(*worn.type, side, a.value("family", 0LL)) == library;
        return n;
    };
    const int advanced = std::max(2, count(craft, "Advanced")), ultimate = std::max(2, count(craft, "Ultimate"));
    struct Line {
        std::string text, section;
        int at;
    };
    std::vector<Line> lines;
    const nlohmann::json& old = arrayOf(item, "lines");
    for (std::size_t i = 0; i < old.size(); ++i)
        lines.push_back({old[i].get<std::string>(), worn.sections[i].value("section", ""), worn.sections[i].value("at", 0)});
    for (const UpgradeChange* c : affixes) {
        nlohmann::json& list = craft[poolOf(c->side)];
        if (c->at < static_cast<int>(list.size())) list[static_cast<std::size_t>(c->at)] = c->entry;
        else list.push_back(c->entry);
        std::erase_if(lines, [&](const Line& l) { return l.section == c->side && l.at == c->at; });
        const auto after = std::ranges::find_if(lines, [&](const Line& l) {
            const int have = orderOf(l.section), mine = orderOf(c->side);
            return have > mine || (have == mine && l.at > c->at);
        });
        std::vector<Line> mine;
        for (const std::string& l : c->lines) mine.push_back({l, c->side, c->at});
        lines.insert(after, mine.begin(), mine.end());
    }
    for (const char* key : {"prefixes", "suffixes"}) {
        std::set<long long> families;
        for (const auto& a : craft[key])
            if (!families.insert(a.value("family", 0LL)).second) return std::nullopt;
    }
    if (count(craft, "Advanced") > advanced || count(craft, "Ultimate") > ultimate) return std::nullopt;
    item["lines"] = nlohmann::json::array();
    for (Line& l : lines) item["lines"].push_back(std::move(l.text));
    return item;
}

bool UpgradeOptions::make(const std::vector<int>& which, std::map<std::string, nlohmann::json>& items, nlohmann::json& parts) const {
    std::map<std::string, std::vector<const UpgradeChange*>> affixes;
    std::set<std::string> legendaries;
    std::set<std::pair<std::string, int>> changedSkills;
    for (int i : which) {
        const UpgradeChange& c = changes_[static_cast<std::size_t>(i)];
        if (c.kind == UpgradeChange::Kind::Affix) {
            affixes[c.slot].push_back(&c);
        } else if (c.kind == UpgradeChange::Kind::Legendary) {
            if (items.contains(c.slot) || !legendaries.insert(c.entry.value("name", "")).second) return false;
            items[c.slot] = c.entry;
        } else if (c.kind == UpgradeChange::Kind::Support) {
            if (!parts.contains("skills")) parts["skills"] = build_["skills"];
            parts["skills"][c.skillKind][static_cast<std::size_t>(c.skill)]["supports"][static_cast<std::size_t>(c.at)] = c.entry;
            changedSkills.insert({c.skillKind, c.skill});
        }
    }
    if (!changedSkills.empty() && slotEnergy(parts["skills"]) - slotEnergy(build_["skills"]) > energyLeft_) return false;
    for (const auto& [slot, list] : affixes) {
        if (items.contains(slot)) return false;   // the affixes of an item that is swapped out
        std::optional<nlohmann::json> item = itemWith(worn_.at(slot), list);
        if (!item) return false;
        items[slot] = std::move(*item);
    }
    return std::ranges::all_of(changedSkills, [&](const auto& s) { return supportsFit(s.first, s.second, parts["skills"]); }) && makeMore(which, parts);
}

// Each new support with all the others on its skill: one may give or take the tag another needs. Kept for each group of
// supports, as reading the cards takes longer than most builds' DPS.
bool UpgradeOptions::supportsFit(const std::string& kind, int index, const nlohmann::json& skills) const {
    const nlohmann::json& skill = skills[kind][static_cast<std::size_t>(index)];
    std::string key = kind + std::to_string(index);
    for (const auto& s : arrayOf(skill, "supports")) key += "|" + (s.is_object() ? s.value("name", "") : std::string());
    {
        const std::lock_guard lock(fitsLock_);
        if (const auto it = fits_.find(key); it != fits_.end()) return it->second;
    }
    const bool ok = [&] {
        std::vector<std::string> names;
        std::set<std::string> families;
        for (const auto& s : arrayOf(skill, "supports"))
            if (s.is_object()) {
                names.push_back(s.value("name", ""));
                if (!families.insert(tob::skillFamily(skills_, names.back())).second) return false;
            }
        for (const std::string& n : names)
            if (tob::supportFits(skills_, skill.value("name", ""), n, nullptr, names) == tob::SupportFit::DoesNotFit) {
                // One the build has now, refused just the same: not these changes' doing.
                const nlohmann::json& before = arrayOf(build_["skills"][kind][static_cast<std::size_t>(index)], "supports");
                std::vector<std::string> was;
                for (const auto& s : before)
                    if (s.is_object()) was.push_back(s.value("name", ""));
                if (std::ranges::find(was, n) == was.end() ||
                    tob::supportFits(skills_, skill.value("name", ""), n, nullptr, was) != tob::SupportFit::DoesNotFit)
                    return false;
            }
        return true;
    }();
    const std::lock_guard lock(fitsLock_);
    fits_[key] = ok;
    return ok;
}

std::optional<nlohmann::json> UpgradeOptions::with(const std::vector<int>& which) const {
    std::map<std::string, nlohmann::json> items;
    nlohmann::json parts = nlohmann::json::object();
    if (!make(which, items, parts)) return std::nullopt;
    nlohmann::json out = build_;
    for (auto& [key, part] : parts.items()) out[key] = std::move(part);
    for (auto& [slot, item] : items) {
        item["slot"] = slot;
        bool there = false;
        for (auto& w : out["items"])
            if (w.value("slot", "") == slot) {
                w = item;
                there = true;
            }
        if (!there) out["items"].push_back(item);
    }
    return out;
}

std::optional<nlohmann::json> UpgradeOptions::without(const std::string& place) const {
    const auto bar = place.find('|');
    const std::string part = place.substr(0, bar);
    if (const auto change = morePlaces_.find(place); change != morePlaces_.end()) return withoutMore(changes_[static_cast<std::size_t>(change->second)]);
    nlohmann::json out = build_;
    if (part == "active" || part == "passive") {
        const auto second = place.find('|', bar + 1);
        out["skills"][part][std::stoul(place.substr(bar + 1, second - bar - 1))]["supports"][std::stoul(place.substr(second + 1))] = nullptr;
        return out;
    }
    nlohmann::json& items = out["items"];
    for (auto it = items.begin(); it != items.end(); ++it) {
        if (it->value("slot", "") != part) continue;
        if (bar == std::string::npos) {
            items.erase(it);
            return out;
        }
        const auto second = place.find('|', bar + 1);
        const std::string side = place.substr(bar + 1, second - bar - 1);
        const int at = std::stoi(place.substr(second + 1));
        const nlohmann::json& sections = worn_.at(part).sections;
        nlohmann::json lines = nlohmann::json::array();
        for (std::size_t i = 0; i < (*it)["lines"].size(); ++i)
            if (sections[i].value("section", "") != side || sections[i].value("at", -1) != at) lines.push_back((*it)["lines"][i]);
        (*it)["lines"] = lines;
        return out;
    }
    return out;
}

nlohmann::json UpgradeOptions::applied(const nlohmann::json& build, const std::vector<int>& which) const {
    std::map<std::string, nlohmann::json> items;
    nlohmann::json parts = nlohmann::json::object();
    if (!make(which, items, parts)) return nullptr;
    nlohmann::json out = build;
    for (auto& [key, part] : parts.items()) out[key] = std::move(part);
    keepOldMemories(out, which);
    long long id = tob::nextItemId(out, "inventory") - 1;
    for (auto& [slot, item] : items) {
        item["id"] = ++id;
        nlohmann::json kept = item;   // the inventory names the kind of slot, not which ring
        if (slot.starts_with("Ring")) kept["slot"] = "Ring";
        out["inventory"].push_back(kept);
        out["equipped"][slot] = id;
        item["slot"] = slot;
        bool there = false;
        for (auto& w : out["items"])
            if (w.value("slot", "") == slot) {
                w = item;
                there = true;
            }
        if (!there) out["items"].push_back(item);
    }
    return out;
}
