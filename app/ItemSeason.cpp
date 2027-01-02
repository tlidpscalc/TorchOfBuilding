#include "ItemSeason.h"

#include "CraftDialog.h"
#include "Editors.h"
#include "HeroEditor.h"
#include "PrismDialog.h"
#include "SlateEditor.h"
#include "tob/Pactspirits.h"

#include <QCoreApplication>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <set>

namespace itemseason {

namespace {

using json = nlohmann::json;
using Lines = std::vector<std::string>;

QString qs(const std::string& s) { return QString::fromStdString(s); }

const json& member(const json& j, const char* key) {
    static const json none;
    if (!j.is_object()) return none;
    const auto it = j.find(key);
    return it == j.end() ? none : *it;
}
std::string textOf(const json& j, const char* key) {
    const json& v = member(j, key);
    return v.is_string() ? v.get<std::string>() : std::string();
}
Lines linesOf(const json& j) {
    Lines out;
    for (const json& l : member(j, "lines"))
        if (l.is_string()) out.push_back(l.get<std::string>());
    return out;
}
std::vector<double> valuesOf(const json& j) {
    std::vector<double> out;
    for (const json& v : member(j, "values"))
        if (v.is_number()) out.push_back(v.get<double>());
    return out;
}

struct Range {
    double low, high;
    int decimals;
};
std::vector<Range> rangesIn(const QString& text) {
    static const QRegularExpression range(QStringLiteral("\\(\\s*(-?[\\d.]+)\\s*[–-]\\s*(-?[\\d.]+)\\s*\\)"));
    const auto decimals = [](const QString& n) { return n.contains('.') ? static_cast<int>(n.size() - n.indexOf('.') - 1) : 0; };
    std::vector<Range> out;
    for (auto it = range.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        const auto [low, high] = std::minmax({m.captured(1).toDouble(), m.captured(2).toDouble()});
        out.push_back({low, high, std::max(decimals(m.captured(1)), decimals(m.captured(2)))});
    }
    return out;
}

// The text with each number or range as "#".
std::string shape(const std::string& text) {
    static const QRegularExpression number(QStringLiteral("\\(\\s*-?[\\d.]+\\s*[–-]\\s*-?[\\d.]+\\s*\\)|\\d+(?:\\.\\d+)?"));
    return qs(text).replace(number, "#").toStdString();
}

void collect(const json& in, std::map<std::string, std::vector<std::string>>& out) {
    if (in.is_string()) {
        auto& list = out[shape(in.get_ref<const std::string&>())];
        if (std::ranges::find(list, in.get_ref<const std::string&>()) == list.end()) list.push_back(in.get<std::string>());
    } else if (in.is_structured()) {
        for (const json& part : in) collect(part, out);
    }
}

// One kind of thing at a time: what each was and is, once however many loadouts and lists hold it.
class Converter {
public:
    Converter(const Data& was, const Data& now, Changes& out) : was_(was), now_(now), out_(out) {}

    void note(const char* kind, const std::string& name, const Lines& before, const std::optional<Lines>& after) {
        Changes::Item item{kind, name, {}, {}};
        if (!after) {
            if (!before.empty() && seen_.insert({kind, name, before, {}}).second && std::ranges::find(out_.kept, std::pair<std::string, std::string>(kind, name)) == out_.kept.end())
                out_.kept.emplace_back(kind, name);
            return;
        }
        if (*after == before || !seen_.insert({kind, name, before, *after}).second) return;
        std::map<std::string, int> left;
        for (const auto& l : before) ++left[l];
        for (const auto& l : *after)
            if (--left[l] < 0) item.added.push_back(l);
        left.clear();
        for (const auto& l : *after) ++left[l];
        for (const auto& l : before)
            if (--left[l] < 0) item.removed.push_back(l);
        out_.changed.push_back(std::move(item));
    }

    // --- Gear ---

    void gear(json& item, const json& before) {
        if (!item.is_object() || !before.is_object()) return;
        const Lines lines = linesOf(before);
        // Worn, in the inventory and in other loadouts: made once.
        const auto [it, fresh] = gear_.try_emplace(json{textOf(before, "slot"), member(before, "craft"), member(before, "lines"), textOf(before, "name")}.dump());
        if (fresh) {
            it->second = gearNow(item, before);
            QCoreApplication::sendPostedEvents();   // what the Crafters left in the queue: each later one searches all of it, 1 s an item in the end
        }
        const json& made = it->second;
        if (!made.is_null()) {
            item["craft"] = made["craft"];
            item["lines"] = made["lines"];
        }
        note("gear", textOf(item, "name"), lines, made.is_null() ? std::nullopt : std::optional(linesOf(made)));
    }

    // The item made again, or null when it cannot be.
    json gearNow(const json& item, const json& before) const {
        if (!member(before, "craft").is_object() || !member(item, "craft").is_object()) return nullptr;
        const QString slot = qs(textOf(before, "slot"));
        const CraftDialog old(was_.craft, slot, before, nullptr, true);
        if (member(old.item(), "lines") != member(before, "lines")) return nullptr;   // not as the Crafter makes it
        json next = item;
        json craft = old.item()["craft"];   // every roll written out
        const json& names = item["craft"];
        for (const char* k : {"base", "type"})
            if (names.contains(k) && craft.contains(k)) craft[k] = names[k];
        const std::string kind = textOf(craft, "kind");
        const std::string type = old.gearTypeName().toStdString();
        const TextMap bases(basePool(was_.craft, type), basePool(now_.craft, craft.contains("type") ? textOf(craft, "type") : type));
        const auto retext = [](json& entry, const TextMap& map) {
            const std::string text = textOf(entry, "text");
            const auto now = map.find(text);
            if (!now) return false;
            entry["values"] = movedRolls(qs(text), valuesOf(entry), qs(*now));
            entry["text"] = *now;
            return true;
        };
        if (craft.contains("base_affixes"))
            for (json& a : craft["base_affixes"])
                if (!retext(a, bases)) return nullptr;
        for (const auto& [key, pool] : {std::pair{"blending", "blending"}, std::pair{"tower", "tower_sequence"}})
            if (craft.contains(key) && !retext(craft[key], TextMap(member(was_.craft.crafting, pool), member(now_.craft.crafting, pool)))) return nullptr;
        if (kind == "legendary") {
            if (!legendary(craft, textOf(member(names, "legendary"), "name"), bases)) return nullptr;
        } else if (craft.contains("organ")) {
            json& organ = craft["organ"];
            const std::string oldName = textOf(organ, "legendary"), newName = textOf(member(names, "organ"), "legendary");
            const json &a = member(was_.craft.legendaries, oldName.c_str()), &b = member(now_.craft.legendaries, newName.c_str());
            if (a.is_null() || b.is_null()) return nullptr;
            organ["legendary"] = newName;
            const TextMap map(a, b);
            for (json& line : organ["lines"]) {
                // "text" is the line as it is without corrosion, the rolls are of the one it has.
                const std::string text = textOf(line, "text");
                const auto now = map.find(text);
                if (!now) return nullptr;
                const auto worn = [&](const json& from, const std::string& plain) {
                    if (line.value("corroded", false))
                        for (const json& l : member(from, "lines"))
                            if (textOf(l, "text") == plain && l.contains("corroded")) return textOf(l, "corroded");
                    return plain;
                };
                line["values"] = movedRolls(qs(worn(a, text)), valuesOf(line), qs(worn(b, *now)));
                line["text"] = *now;
            }
        }
        next["craft"] = craft;
        if (kind != "legendary") {   // the affixes: what their tier gives now
            const CraftDialog now(now_.craft, slot, next, nullptr, true);
            for (const auto& [key, suffix] : {std::pair{"prefixes", false}, std::pair{"suffixes", true}})
                for (std::size_t i = 0; i < craft[key].size() && i < 3; ++i) {
                    const QString text = now.affixRoll(suffix, static_cast<int>(i));
                    if (text.isEmpty()) return nullptr;
                    craft[key][i]["values"] = movedRolls(old.affixRoll(suffix, static_cast<int>(i)), valuesOf(craft[key][i]), text);
                }
            next["craft"] = craft;
        }
        const CraftDialog made(now_.craft, slot, next, nullptr, true);
        const json out = made.item();
        if (out["craft"] == old.item()["craft"] && out["lines"] == before["lines"]) return {{"craft", names}, {"lines", before["lines"]}};   // nothing of it changed
        return sameChoices(craft, out["craft"]) ? json{{"craft", out["craft"]}, {"lines", out["lines"]}} : json();
    }

    // A legendary's lines by what they say: one worded anew at the same place is the new one, as a new drop has it.
    bool legendary(json& craft, const std::string& newName, const TextMap& bases) const {
        json& saved = craft["legendary"];
        const json &a = member(was_.craft.legendaries, textOf(saved, "name").c_str()), &b = member(now_.craft.legendaries, newName.c_str());
        if (a.is_null() || b.is_null()) return false;
        saved["name"] = newName;
        const json &oldLines = member(a, "lines"), &newLines = member(b, "lines");
        json lines = json::array();
        std::set<std::size_t> used;
        const auto from = [&](std::size_t i) -> std::optional<std::size_t> {   // the old line the new one at i is
            for (std::size_t k = 0; k < oldLines.size() && k < saved["lines"].size(); ++k)
                if (const std::size_t at = (i + k) % oldLines.size(); at < saved["lines"].size() && !used.contains(at) && shape(textOf(oldLines[at], "text")) == shape(textOf(newLines[i], "text"))) return at;
            return std::nullopt;
        };
        for (std::size_t i = 0; i < newLines.size(); ++i) {
            const auto at = from(i);
            if (!at) {
                const QString text = qs(textOf(newLines[i], "text"));
                lines.push_back({{"corroded", false}, {"values", RollEditor::newRolls(text)}});
                continue;
            }
            used.insert(*at);
            json line = saved["lines"][*at];
            const bool corroded = line.value("corroded", false) && newLines[i].contains("corroded");
            const int lower = static_cast<int>(member(newLines[i], "lower").size());
            const int tier = corroded ? 0 : std::min(line.value("tier", 1), 1 + lower);
            line["values"] = movedRolls(qs(legendaryLineText(oldLines[*at], line.value("corroded", false) ? 0 : line.value("tier", 1))), valuesOf(line), qs(legendaryLineText(newLines[i], tier)));
            line["corroded"] = corroded;
            if (line.contains("tier")) line["tier"] = tier;
            lines.push_back(std::move(line));
        }
        saved["lines"] = std::move(lines);
        const TextMap map(a, b);
        if (saved.contains("choices"))
            for (json& c : saved["choices"]) {
                const auto now = map.find(textOf(c, "option"));
                if (!now) return false;
                const std::string group = textOf(c, "group") + (c.value("corroded", false) ? " Corroded" : "");
                const auto worn = [&](const json& l, const std::string& option) {   // the option as it is corroded: at its place in that list
                    const json &plain = member(member(l, "variants"), textOf(c, "group").c_str()), &own = member(member(l, "variants"), group.c_str());
                    const auto it = std::find(plain.begin(), plain.end(), json(option));
                    const auto at = it - plain.begin();
                    return it != plain.end() && at < static_cast<std::ptrdiff_t>(own.size()) && own[static_cast<std::size_t>(at)].is_string() ? own[static_cast<std::size_t>(at)].get<std::string>() : option;
                };
                c["values"] = movedRolls(qs(worn(a, textOf(c, "option"))), valuesOf(c), qs(worn(b, *now)));
                c["option"] = *now;
                c["index"] = savedOption(b, {{"group", c["group"]}, {"index", c["index"]}, {"option", *now}});
            }
        std::vector<json*> added;
        if (saved.contains("mutation")) added.push_back(&saved["mutation"]);
        if (saved.contains("aember"))
            for (json& r : saved["aember"]) added.push_back(&r);
        for (json* r : added) {
            const auto now = bases.find(textOf(*r, "text"));
            if (!now) return false;
            (*r)["values"] = movedRolls(qs(textOf(*r, "text")), valuesOf(*r), qs(*now));
            (*r)["text"] = *now;
        }
        return true;
    }

    static json basePool(const CraftData& data, const std::string& type) {
        const json& t = member(data.gearTypes, type.c_str());
        if (t.is_object()) return json::array({member(t, "base_affixes"), member(t, "corrosion_base")});
        return member(data.vorax, type.c_str()).is_null() ? data.vorax : member(data.vorax, type.c_str());
    }

    // The Crafter took every pick: one it lacks is silently another, or none.
    static bool sameChoices(json wanted, json made) {
        const auto plain = [](json& craft) {
            for (const char* key : {"prefixes", "suffixes", "base_affixes"})
                if (craft.contains(key))
                    for (json& a : craft[key]) a.erase("values");
            for (const char* key : {"blending", "tower"})
                if (craft.contains(key)) craft[key].erase("values");
            if (craft.contains("organ"))
                for (json& l : craft["organ"]["lines"])
                    for (const char* key : {"values", "resolved"}) l.erase(key);
            if (craft.contains("legendary")) {
                json& l = craft["legendary"];
                for (const char* key : {"lines", "choices", "aember"})
                    if (l.contains(key))
                        for (json& a : l[key]) a.erase("values");
                if (l.contains("mutation")) l["mutation"].erase("values");
            }
        };
        plain(wanted);
        plain(made);
        return wanted == made;
    }

    // --- Memories ---

    void memory(json& entry, const json& before, int slot, const json& buildNow, const json& buildBefore) {
        if (!entry.is_object() || !before.is_object()) return;
        json next = entry;
        const bool made = HeroEditor::toSeason(was_.craft.crafting, now_.craft.crafting, next, before, slot, HeroEditor::baseSlotIn(buildBefore).factor, HeroEditor::baseSlotIn(buildNow).factor);
        if (made) entry = std::move(next);
        note("memories", textOf(entry, "name"), linesOf(before), made ? std::optional(linesOf(entry)) : std::nullopt);
    }

    // --- Slates ---

    void slate(json& s) {
        if (!slates_) slates_.emplace(was_.craft.slates, now_.craft.slates);
        const std::string kind = textOf(s, "kind");
        if (kind == "sparks") return;   // copies its neighbours
        const Lines before = talentsOf(s);
        bool whole = kind != "custom" && !kind.empty();
        const auto take = [&](json& text) {
            if (const auto now = slates_->find(text.get<std::string>())) text = *now;
            else whole = false;   // the others are still taken
        };
        if (whole) {
            for (const char* key : {"fixed", "branded"})
                if (s.contains(key) && s[key].is_array())
                    for (json& t : s[key])
                        if (t.is_string()) take(t);
            if (s.contains("mods") && s["mods"].is_array())
                for (json& m : s["mods"])
                    if (member(m, "text").is_string()) take(m["text"]);
            if (kind == "god" || (kind == "legendary" && member(s, "mods").is_array() && !s["mods"].empty())) SlateEditor::writeLines(s);
        }
        const std::string name = textOf(s, "name").empty() ? textOf(s, "god") + textOf(s, "divinity") : textOf(s, "name");
        note("slates", name, before, talentsOf(s));
        if (!whole) note("slates", name, before.empty() ? linesOf(s) : before, std::nullopt);
    }
    static Lines talentsOf(const json& s) {
        Lines out;
        for (const char* key : {"fixed", "branded"})
            for (const json& t : member(s, key))
                if (t.is_string()) out.push_back(t.get<std::string>());
        for (const json& m : member(s, "mods"))
            if (member(m, "text").is_string()) out.push_back(textOf(m, "text"));
        return out;
    }

    // --- Pactspirits ---

    void pacts(json& page, const json& before) {
        if (!page.is_array() || !before.is_array()) return;
        json old = before, next = page;
        for (json* list : {&old, &next})
            for (json& p : *list)
                if (!p.is_object()) p = json::object();
        tob::pact::writeLines(old, was_.craft.pactspirits, was_.craft.fates);
        const auto fate = [&](json& f, const json& was) {
            const json *a = tob::pact::fateNamed(was_.craft.fates, textOf(was, "name")), *b = tob::pact::fateNamed(now_.craft.fates, textOf(f, "name"));
            if (!a || !b) return textOf(f, "name").empty();
            if (f.contains("values") && !f["values"].empty()) f["values"] = movedRolls(joined(*a), valuesOf(f), joined(*b));
            return true;
        };
        std::vector<bool> made;
        for (std::size_t i = 0; i < next.size(); ++i) {
            json& p = next[i];
            bool ok = textOf(p, "kind") == "pact" && i < old.size() && before[i].is_object() && linesOf(old[i]) == linesOf(before[i]) && now_.craft.pactspirits.contains(textOf(p, "name"));
            if (ok && member(p, "fates").is_object())
                for (auto& [key, f] : p["fates"].items()) ok = fate(f, member(before[i]["fates"], key.c_str())) && ok;
            if (ok && member(member(p, "undetermined"), "slots").is_array())
                for (std::size_t k = 0; k < p["undetermined"]["slots"].size(); ++k)
                    if (json& f = p["undetermined"]["slots"][k]; f.is_object()) ok = fate(f, before[i]["undetermined"]["slots"][k]) && ok;
            made.push_back(ok);
        }
        tob::pact::writeLines(next, now_.craft.pactspirits, now_.craft.fates);
        for (std::size_t i = 0; i < page.size() && i < before.size(); ++i) {
            if (textOf(page[i], "name").empty()) continue;
            if (made[i]) page[i] = next[i];
            note("pactspirits", textOf(page[i], "name"), linesOf(before[i]), made[i] ? std::optional(linesOf(page[i])) : std::nullopt);
        }
    }
    static QString joined(const json& fate) {
        QStringList out;
        for (const std::string& l : linesOf(fate)) out << qs(l);
        return out.join(" | ");
    }

    // --- Canvas supports and Activation Mediums ---

    void support(json& sup, const json& before) {
        if (!sup.is_object() || !before.is_object()) return;
        const std::string name = textOf(sup, "name");
        const json &a = member(was_.skills, textOf(before, "name").c_str()), &b = member(now_.skills, name.c_str());
        const bool canvas = SkillsEditor::isCanvasSupport(name);
        if (!canvas && (member(sup, "values").empty() || a.is_null())) return;   // no rolls of its own: read from the card
        const QString was = a.is_null() ? QString() : SkillsEditor::supportTemplate(a, before).join(" | "), now = b.is_null() ? QString() : SkillsEditor::supportTemplate(b, sup).join(" | ");
        const Lines lines = canvas ? linesOf(before) : Lines{RollEditor::resolve(was, valuesOf(before)).toStdString()};
        const auto split = [](const QString& text) {
            Lines out;
            for (const QString& l : text.split(" | ", Qt::SkipEmptyParts)) out.push_back(l.toStdString());
            return out;
        };
        if (was.isEmpty() || now.isEmpty() || RollEditor::inRange(was, valuesOf(before)) != valuesOf(before) || (canvas && split(RollEditor::resolve(was, valuesOf(before))) != lines)) return note("supports", name, lines, std::nullopt);
        const std::vector<double> values = movedRolls(was, valuesOf(before), now);
        sup["values"] = values;
        if (canvas) sup["lines"] = split(RollEditor::resolve(now, values));
        note("supports", name, canvas ? lines : split(qs(lines.front())), split(RollEditor::resolve(now, values)));
    }

    // --- Prisms ---

    void prism(json& p) {
        if (!p.is_object() || p.empty()) return;
        if (!prisms_) prisms_.emplace(was_.craft.prisms, now_.craft.prisms);
        const Lines before = prismLines(p);
        static constexpr const char* kMade[] = {"core_add", "core_replace", "slot2", "slot3"};
        const auto same = [&](const json& x, const json& y) { return std::ranges::all_of(kMade, [&](const char* k) { return member(x, k) == member(y, k); }); };
        const json old = PrismDialog(was_.craft.prisms, p).prism();
        json next = p;
        bool ok = same(old, p);
        for (const auto& [text, values] : {std::pair{"base_text", "base_values"}, std::pair{"slot2_text", "slot2_values"}, std::pair{"slot3_text", "slot3_values"}}) {
            if (!ok || textOf(p, text).empty()) continue;
            const auto now = prisms_->find(textOf(p, text));
            ok = now.has_value();
            if (!ok) break;
            next[text] = *now;
            if (std::string(text) != "base_text") next[values] = movedRolls(qs(textOf(p, text)), valuesOf({{"values", member(p, values)}}), qs(*now));
        }
        if (ok) {
            const json made = PrismDialog(now_.craft.prisms, next).prism();
            for (const char* text : {"base_text", "slot2_text", "slot3_text"}) ok = ok && member(made, text) == member(next, text);
            if (ok)
                for (const char* k : {"core_add", "core_replace", "slot2", "slot3", "base_text", "base_values", "slot2_text", "slot2_values", "slot3_text", "slot3_values"})
                    if (made.contains(k) && p.contains(k)) p[k] = made[k];
        }
        note("prisms", textOf(p, "name"), before, ok ? std::optional(prismLines(p)) : std::nullopt);
    }
    static Lines prismLines(const json& p) {
        Lines out;
        for (const char* key : {"core_replace", "core_add"})
            for (const json& l : member(p, key))
                if (l.is_string()) out.push_back(l.get<std::string>());
        for (const char* key : {"slot2", "slot3"})
            if (!textOf(p, key).empty()) out.push_back(textOf(p, key));
        return out;
    }

    // --- A build's own fields, or one loadout's ---

    void parts(json& now, const json& before, const json& buildNow, const json& buildBefore) {
        const auto pairs = [&](const char* key, auto use) {
            if (!member(now, key).is_array()) return;
            const json& old = member(before, key);
            for (std::size_t i = 0; i < now[key].size() && i < old.size(); ++i) use(now[key][i], old[i], static_cast<int>(i));
        };
        for (const char* key : {"inventory", "items"}) pairs(key, [&](json& i, const json& old, int) { gear(i, old); });
        pairs("memory_inventory", [&](json& m, const json& old, int) { memory(m, old, -1, buildNow, buildBefore); });
        pairs("slates", [&](json& s, const json&, int) { if (s.is_object()) slate(s); });
        pairs("prism_inventory", [&](json& p, const json&, int) { prism(p); });
        pairs("talents", [&](json& page, const json&, int) { if (page.is_object() && page.contains("prism")) prism(page["prism"]); });
        if (now.contains("pactspirits")) pacts(now["pactspirits"], member(before, "pactspirits"));
        // After every revival has its new number: the Base Trait memory's lines depend on it.
        for (const int pass : {0, 1})
            pairs("hero_memories", [&](json& m, const json& old, int i) { if ((i < 3) == (pass == 0)) memory(m, old, i, now, before); });
        const auto supports = [&](json& skill, const json& old) {
            if (member(skill, "supports").is_array())
                for (std::size_t i = 0; i < skill["supports"].size() && i < member(old, "supports").size(); ++i) support(skill["supports"][i], old["supports"][i]);
        };
        for (const char* kind : {"active", "passive"})
            if (member(member(now, "skills"), kind).is_array())
                for (std::size_t i = 0; i < now["skills"][kind].size(); ++i) supports(now["skills"][kind][i], before["skills"][kind][i]);
    }

private:
    const Data &was_, &now_;
    Changes& out_;
    std::set<std::tuple<std::string, std::string, Lines, Lines>> seen_;
    std::map<std::string, json> gear_;
    std::optional<TextMap> slates_, prisms_;
};

} // namespace

std::vector<double> movedRolls(const QString& was, const std::vector<double>& values, const QString& now) {
    const std::vector<Range> before = rangesIn(was), after = rangesIn(now);
    std::vector<double> out = RollEditor::newRolls(now);
    out.resize(after.size());
    for (std::size_t i = 0; i < after.size() && i < before.size(); ++i) {
        const Range &a = before[i], &b = after[i];
        const double value = i < values.size() ? values[i] : a.high;
        if (a.low == b.low && a.high == b.high && i < values.size()) {
            out[i] = value;
            continue;
        }
        const double part = a.high > a.low ? std::clamp((value - a.low) / (a.high - a.low), 0.0, 1.0) : 1.0;
        const double scale = std::pow(10.0, b.decimals);
        out[i] = std::clamp(std::round((b.low + part * (b.high - b.low)) * scale) / scale, b.low, b.high);
    }
    return out;
}

TextMap::TextMap(const nlohmann::json& was, const nlohmann::json& now) {
    collect(was, was_);
    collect(now, now_);
}

std::optional<std::string> TextMap::find(const std::string& text) const {
    const std::string key = shape(text);
    const auto now = now_.find(key);
    if (now == now_.end()) return std::nullopt;
    const std::vector<std::string>& news = now->second;
    if (const auto was = was_.find(key); was != was_.end()) {
        const auto at = std::ranges::find(was->second, text);
        if (at != was->second.end()) {
            if (was->second.size() == news.size()) return news[static_cast<std::size_t>(at - was->second.begin())];
            if (news.size() == 1) return news.front();
        }
    }
    return std::ranges::find(news, text) != news.end() ? std::optional(text) : std::nullopt;   // one the old data lacks is nobody's
}

Changes convert(nlohmann::json& build, const nlohmann::json& before, const Data& was, const Data& now) {
    Changes out;
    if (!build.is_object() || !before.is_object()) return out;
    Converter c(was, now, out);
    c.parts(build, before, build, before);
    const json& loadouts = member(member(before, "loadouts"), "list");
    for (std::size_t i = 0; loadouts.is_array() && i < loadouts.size(); ++i)
        if (member(loadouts[i], "parts").is_object()) c.parts(build["loadouts"]["list"][i]["parts"], loadouts[i]["parts"], build, before);
    return out;
}

} // namespace itemseason
