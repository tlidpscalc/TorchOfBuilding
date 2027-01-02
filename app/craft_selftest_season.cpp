// The Crafter self-check's "season" area: what Convert writes again with another season's data (ItemSeason.h). With the same
// data every build comes back as it is; with data whose ranges are doubled, each roll keeps its place in its range.
#include "craft_selftest.h"

#include "ItemSeason.h"

#include <chrono>
#include <iostream>
#include <regex>
#include <set>

namespace {

using nlohmann::json;

// Each range and, past 1, each other number of the game's texts doubled, as a season that raised everything would have it.
void doubled(json& in) {
    if (in.is_string()) {
        static const std::regex range(R"(\((\d+)(–|-)(\d+)\))");
        if (in.get_ref<const std::string&>().find('(') == std::string::npos) return;
        std::string text = in.get<std::string>(), out;
        auto from = text.cbegin();
        for (std::smatch m; std::regex_search(from, text.cend(), m, range); from = m.suffix().first)
            out += m.prefix().str() + "(" + std::to_string(2 * std::stoi(m[1])) + m[2].str() + std::to_string(2 * std::stoi(m[3])) + ")";
        in = out + std::string(from, text.cend());
    } else if (in.is_structured()) {
        for (json& part : in) doubled(part);
    }
}

// Every list of lines in a build.
void linesIn(const json& in, std::vector<json>& out) {
    if (!in.is_structured()) return;
    if (in.is_object())
        for (const char* key : {"lines", "core_add", "core_replace", "slot2", "slot3", "fixed", "branded", "mods"})
            if (in.contains(key) && !(in[key].is_array() && !in[key].empty() && in[key][0].is_object() && in[key][0].contains("values"))) out.push_back(in[key]);
    for (const json& part : in) linesIn(part, out);
}

const itemseason::Changes::Item* changedOf(const itemseason::Changes& c, const std::string& kind, const std::string& line) {
    for (const auto& i : c.changed)
        if (i.kind == kind && std::ranges::find(i.added, line) != i.added.end()) return &i;
    return nullptr;
}

void checkRolls() {
    const auto moved = [](const char* was, std::vector<double> v, const char* now) { return itemseason::movedRolls(QString::fromUtf8(was), v, QString::fromUtf8(now)); };
    check(moved("+(40–50)% damage", {45}, "+(60–80)% damage") == std::vector<double>{70} && moved("+(40–50)% damage", {}, "+(60–80)% damage") == std::vector<double>{80} &&
              moved("+(1–2) and (0.5–0.9)", {1, 0.7}, "+(3–9) and (1.0–2.0)") == std::vector<double>{3, 1.5} && moved("+5% damage", {}, "+(1–9)% damage") == std::vector<double>{9} &&
              moved("+(1–9)% damage", {4}, "+5% damage").empty() && moved("(-25–-15)% damage taken", {-20}, "(-35–-15)% damage taken") == std::vector<double>{-25},
          "a roll keeps its place in its range");
    const itemseason::TextMap map(json{"+(1–2) Life", "+(3–4) Life", "+5 Mana", "Old words"}, json{"+(2–3) Life", "+(5–6) Life", "+7 Mana", "New words"});
    check(map.find("+(3–4) Life") == "+(5–6) Life" && map.find("+5 Mana") == "+7 Mana" && !map.find("Old words") && !map.find("+9 Strength"), "a text is found by its words, its tier by its place");
}

} // namespace

void selftestSeason(const Selftest& self) {
    checkRolls();
    const itemseason::Data now{self.data, self.game.skills};
    CraftData twice = self.data;
    for (json* part : {&twice.gearTypes, &twice.vorax, &twice.crafting, &twice.legendaries, &twice.prisms, &twice.slates, &twice.pactspirits, &twice.fates}) doubled(*part);
    json skills = self.game.skills;
    doubled(skills);
    const itemseason::Data raised{twice, skills};

    int builds = 0, wrong = 0;
    std::map<std::string, int> kept, changed;
    std::set<std::string> keptNames;
    double ms = 0;
    for (const auto& f : std::filesystem::directory_iterator(self.dataDir / "builds")) {
        if (f.path().extension() != ".json") continue;
        // Dev: TOB_SEASON_BUILD=<name> or all. A build takes 1-4 s, so a few that differ most by default.
        static const std::set<std::string> kSome = {"Mia_Sage_2", "youga_ultimate_one", "Rehan2_FrostSpike", "Erika1_GhostBladeEinherjar_test", "Girth_Rosa"};
        const std::string only = env("TOB_SEASON_BUILD") ? env("TOB_SEASON_BUILD") : "";
        if (only.empty() ? !kSome.contains(f.path().stem().string()) : only != "all" && only != f.path().stem().string()) continue;
        const json original = readJson(f.path());
        json same = original, more = original;
        const itemseason::Changes none = itemseason::convert(same, original, now, now);
        std::vector<json> a, b;
        linesIn(original, a);
        linesIn(same, b);
        ++builds;
        if (a != b || !none.changed.empty()) {
            ++wrong;
            std::cout << "    " << f.path().filename().string() << ": " << json::diff(original, same).dump().substr(0, 500) << "\n";
            for (const auto& i : none.changed) std::cout << "      " << i.kind << " " << i.name << ": " << json(i.removed).dump() << " -> " << json(i.added).dump() << "\n";
        }
        for (const auto& [kind, name] : none.kept) ++kept[kind], keptNames.insert(f.path().stem().string() + ": " + kind + " " + name);
        const auto start = std::chrono::steady_clock::now();
        const itemseason::Changes up = itemseason::convert(more, original, now, raised);
        ms = std::max(ms, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        for (const auto& i : up.changed) ++changed[i.kind];
        json back = more;
        itemseason::convert(back, more, raised, now);
        std::vector<json> c;
        linesIn(back, c);
        if (f.path().stem() == "Mia_Sage_2") {
            check(changedOf(up, "gear", "+866 Max Energy Shield") && changedOf(up, "gear", "+84% Projectile Speed"), "a crafted item's affixes at the place of their rolls (433, 42%)");
            check(changedOf(up, "gear", "+544 gear Energy Shield"), "a legendary's line (272)");
            check(changedOf(up, "gear", "+28% Cold Infiltration Effect"), "a Vorax limb's (14%)");
            check(changedOf(up, "memories", "+80% Skill Area"), "a memory's affix (40%)");
            check(c == a, "and back again with the old data");
        }
    }
    for (const auto& [kind, n] : kept) std::cout << "    kept as they are: " << n << " " << kind << "\n";
    for (const auto& n : keptNames) std::cout << "      " << n << "\n";
    for (const auto& [kind, n] : changed) std::cout << "    changed with doubled ranges: " << n << " " << kind << "\n";
    std::cout << "    the slowest build took " << static_cast<int>(ms) << " ms\n";
    check(builds > 0 && wrong == 0, "with the same data every build keeps its lines");
    if (!env("TOB_SEASON_BUILD"))
        for (const char* kind : {"gear", "memories", "pactspirits", "supports"}) check(changed[kind] > 5, std::string("with other data they change: ") + kind);
}
