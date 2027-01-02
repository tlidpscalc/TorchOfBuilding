// Parser coverage report: runs every modifier line in the scraped tlidb data through the engine's
// parser and writes a Markdown summary plus a ranked list of unsupported wordings.
//
// Usage: tob_coverage <data dir> <output.md>
// One build: <data dir> --build <build.json> prints text; with --json alone after it, one JSON object (json_report.h).
// With --diagnostics alone after the build, only the unsupported and inert lines, without calculating DPS.
// Many builds, one a line on the standard input: <data dir> --serve (serve.h).
// Upgrade sets from options given as JSON: <data dir> --upgrades <request.json | -> [--threads <n>] (upgrades_json.h).
// Pinned DPS (ctest "DPS pinned: <build>"): --check-dps <build.json> <baselines.json> compares one build's main skill
// DPS with its pinned value, and buildDps with the full calculation (pinned or not); --pin-dps <baselines.json> writes every build's current DPS (only when a change is meant).

#include "tob/Build.h"
#include "tob/GameData.h"
#include "tob/ModParser.h"
#include "tob/SkillDps.h"
#include "tob/Upgrades.h"

#include "json_report.h"
#include "serve.h"
#include "text_report.h"
#include "upgrades_json.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <map>
#include <regex>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#if defined(_WIN32) && defined(_DEBUG)
#include <crtdbg.h>
#include <cstdlib>
#include <initializer_list>
#endif

using namespace tob;

namespace {

struct Line {
    std::string category;
    std::string source;
    std::string text;
};

nlohmann::json readJson(const std::string& path) {
    std::ifstream in(path);
    if (!in) return nlohmann::json();
    return nlohmann::json::parse(in);
}

// Legendary affixes are ranges: "+(340–408) gear Energy Shield". Use the top of the range.
std::string resolveRanges(const std::string& s) {
    static const std::regex kRange(R"(\((-?\d+(?:\.\d+)?)(?:\xE2\x80\x93|-)(-?\d+(?:\.\d+)?)\))");
    return std::regex_replace(s, kRange, "$2");
}

// Wording shape: numbers replaced by '#', so lines that differ only in values group together.
std::string shapeOf(const std::string& s) {
    static const std::regex kNumber(R"([+-]?\d+(?:\.\d+)?)");
    return std::regex_replace(normalizeText(s), kNumber, "#");
}

// A line the parser does not know whole, as a build's loader takes it apart before parsing: joined card lines one by one and a
// Spirit Magus support's run-together pair (load/Skills.cpp), a ring side or worn Boots (load/Gear.cpp), a line given to an Aura
// (Build.cpp), a Dual Kismet's heading (Pactspirits.cpp); a named effect's own lines are the Keystones'. Empty: nothing left to read.
std::vector<std::string> loaderParts(const std::string& text, const nlohmann::json& keystones) {
    static const std::regex kJoin(R"(\s*(?:\\n|\n)\s*)");
    static const std::regex kWorn(R"(^(.+?) when equipped (?:in the (?:left|right) ring slot|with boots)$)", std::regex::icase);
    static const std::regex kGiven(R"(^Precise: .+? gains an additional (?:base )?effect: (.+)$)");
    static const std::regex kSealed(R"(^(Origin of Spirit Magus .*[A-Za-z])(-[\d.]+% Sealed Mana Compensation for the supported skill)$)");
    std::smatch m;
    if (keystones.contains(text) || text.find("of this Kismet on the same pact page") != std::string::npos) return {};
    if (std::regex_match(text, m, kWorn) || std::regex_match(text, m, kGiven)) return {m[1].str()};
    if (std::regex_match(text, m, kSealed)) return {m[1].str(), m[2].str()};
    std::vector<std::string> out;
    for (std::sregex_token_iterator it(text.begin(), text.end(), kJoin, -1), end; it != end; ++it)
        if (it->length() > 0) out.push_back(it->str());
    return out;
}

void collectSkills(const nlohmann::json& skills, std::vector<Line>& out) {
    for (auto it = skills.begin(); it != skills.end(); ++it) {
        const auto& s = it.value();
        bool support = false;
        for (const auto& t : s.value("tags", nlohmann::json::array())) support |= t.get<std::string>() == "Support";
        const std::string category = support ? "Support skills" : "Skills";
        const auto& levels = s.value("levels", nlohmann::json::array());
        if (!levels.empty()) {
            const auto& row = levels[std::min<std::size_t>(19, levels.size() - 1)];
            for (const auto& l : row["text"]) out.push_back({category, it.key(), l.get<std::string>()});
        } else {
            // Canvas supports and skills without a level table: use the card description.
            std::set<std::string> seen;
            for (const auto& block : s.value("description", nlohmann::json::array()))
                for (const auto& l : block)
                    if (seen.insert(l.get<std::string>()).second) out.push_back({category, it.key(), l.get<std::string>()});
        }
    }
}

void addSplit(std::vector<Line>& out, const std::string& category, const std::string& source, const std::string& text,
              const std::string& separator);

void collectLegendaries(const nlohmann::json& legendaries, std::vector<Line>& out) {
    for (auto it = legendaries.begin(); it != legendaries.end(); ++it) {
        for (auto v = it.value()["variants"].begin(); v != it.value()["variants"].end(); ++v)
            for (const auto& l : v.value()) addSplit(out, "Legendary gear", it.key(), l.get<std::string>(), " | ");
    }
}

void collectBoards(const nlohmann::json& boards, std::vector<Line>& out) {
    for (const auto& b : boards) {
        const std::string name = b.value("name", "");
        for (const auto& n : b["nodes"])
            for (const auto& l : n["mods"]) out.push_back({"Talent nodes", name, l.get<std::string>()});
        for (const auto& c : b["core_talents"])
            for (const auto& l : c["mods"]) out.push_back({"Core talents", name + ": " + c.value("name", ""), l.get<std::string>()});
    }
}

void collectTraits(const nlohmann::json& traits, std::vector<Line>& out) {
    for (const auto& t : traits) {
        for (const auto& n : t["nodes"]) {
            const auto& levels = n["levels"];
            if (levels.empty()) continue;
            const auto& top = levels.back();   // highest level shows every line the trait has
            for (const char* key : {"affix", "server_affix"})
                for (const auto& l : top[key]) out.push_back({"Hero traits", n.value("name", ""), l.get<std::string>()});
        }
    }
}

// One text that holds several lines: " | " between an affix's lines, "; " between a Pactspirit level's.
void addSplit(std::vector<Line>& out, const std::string& category, const std::string& source, const std::string& text,
              const std::string& separator = " | ") {
    // A Memory Revival affix ends in its trait label, "Hero Trait Exclusive: <hero> | <trait>"; the app cuts it off
    // (HeroEditor), so the bare trait name after it is not a line of its own.
    if (const auto label = text.find(" | Hero Trait Exclusive"); label != std::string::npos) {
        addSplit(out, category, source, text.substr(0, label), separator);
        return;
    }
    std::size_t start = 0;
    for (std::size_t at; (at = text.find(separator, start)) != std::string::npos; start = at + separator.size())
        out.push_back({category, source, text.substr(start, at - start)});
    out.push_back({category, source, text.substr(start)});
}

void addStrings(std::vector<Line>& out, const std::string& category, const std::string& source, const nlohmann::json& list) {
    if (!list.is_array()) return;
    for (const auto& l : list)
        if (l.is_string()) addSplit(out, category, source, l.get<std::string>());
        else if (l.is_object() && l.contains("text")) addSplit(out, category, source, l.value("text", ""));
}

// Gear and Vorax affixes: every tier's wording, the base affixes and the Corrosion Base pool.
void collectGear(const nlohmann::json& types, const std::string& category, std::vector<Line>& out) {
    for (auto it = types.begin(); it != types.end(); ++it) {
        if (!it.value().is_object()) continue;
        for (const char* key : {"prefixes", "suffixes", "base_affixes", "corrosion_base"})
            addStrings(out, category, it.key(), it.value().value(key, nlohmann::json::array()));
        for (const auto& b : it.value().value("bases", nlohmann::json::array()))
            addStrings(out, category, it.key() + ": " + b.value("name", ""), b.value("lines", nlohmann::json::array()));
    }
}

// Hero Memory affixes and the other crafting pools (blending, Tower Sequence, Memory Revival...).
void collectCrafting(const nlohmann::json& crafting, std::vector<Line>& out) {
    for (auto it = crafting.begin(); it != crafting.end(); ++it) {
        if (it.key() == "hero_memories") {
            for (auto mem = it.value().begin(); mem != it.value().end(); ++mem)
                for (auto pool = mem.value().begin(); pool != mem.value().end(); ++pool)
                    addStrings(out, "Hero Memories", mem.key() + ": " + pool.key(), pool.value());
        } else {
            addStrings(out, "Crafting pools", it.key(), it.value());
        }
    }
}

void collectSlates(const nlohmann::json& slates, std::vector<Line>& out) {
    for (const char* key : {"pools", "banishment_effects"}) {
        const nlohmann::json pools = slates.value(key, nlohmann::json::object());
        for (auto it = pools.begin(); it != pools.end(); ++it) addStrings(out, "Slates", it.key(), it.value());
    }
}

void collectPactspirits(const nlohmann::json& pacts, const nlohmann::json& fates, std::vector<Line>& out) {
    for (auto it = pacts.begin(); it != pacts.end(); ++it) {
        if (!it.value().is_object()) continue;
        const nlohmann::json levels = it.value().value("levels", nlohmann::json::object());
        if (!levels.empty())   // the highest level lists every line
            for (const auto& l : std::prev(levels.end()).value())
                if (l.is_string()) addSplit(out, "Pactspirits", it.key(), l.get<std::string>(), "; ");
        for (const auto& n : it.value().value("nodes", nlohmann::json::array()))
            addStrings(out, "Pactspirits", it.key() + ": " + n.value("name", ""), n.value("lines", nlohmann::json::array()));
    }
    for (const auto& f : fates) addStrings(out, "Fates", f.value("name", ""), f.value("lines", nlohmann::json::array()));
}

void collectFollowers(const nlohmann::json& followers, const nlohmann::json& mods, const nlohmann::json& modules,
                      std::vector<Line>& out) {
    for (const auto& f : followers) addStrings(out, "Followers", f.value("title", ""), f.value("lines", nlohmann::json::array()));
    for (auto it = mods.begin(); it != mods.end(); ++it)
        for (const char* pool : {"drop", "temper"})
            for (const auto& m : it.value().value(pool, nlohmann::json::array()))
                addStrings(out, "Follower mods", it.key() + ": " + m.value("name", ""), m.value("lines", nlohmann::json::array()));
    for (auto it = modules.begin(); it != modules.end(); ++it)
        addStrings(out, "Module affixes", it.key(), it.value().value("lines", nlohmann::json::array()));
}

// Prism lines as loadTalents reads them: slot 2's "All <type> Talent within the area also gain: X" adds X (its parts
// split at " | "), slot 3's "When activating N Legendary Medium Talent within the area, X" adds X, and a core mutation
// adds its penalty (the part before " | ").
void collectPrisms(const nlohmann::json& prisms, const nlohmann::json& keystones, std::vector<Line>& out) {
    static const std::regex kWithinArea(R"(^All (?:Micro|Medium|Legendary Medium) Talent within the area also gain: (.*)$)");
    static const std::regex kActivating(R"(^When activating \d+ Legendary Medium Talent within the area, (.*)$)");
    addStrings(out, "Prisms", "base", prisms.value("base", nlohmann::json::array()));
    for (const char* key : {"slot2", "slot3"})
        for (const auto& e : prisms.value(key, nlohmann::json::array())) {
            const std::string text = e.is_string() ? e.get<std::string>() : e.value("text", "");
            std::smatch m;
            if (std::regex_match(text, m, kWithinArea)) addSplit(out, "Prisms", key, m[1].str(), " | ");
            else if (std::regex_match(text, m, kActivating)) addSplit(out, "Prisms", key, m[1].str(), " | ");
            else if (text.find("Mutated Core Talents") != std::string::npos) out.push_back({"Prisms", key, text.substr(0, text.find(" | "))});
            else addSplit(out, "Prisms", key, text, " | ");
        }
    const nlohmann::json replacements = prisms.value("replacements", nlohmann::json::object());
    for (auto it = replacements.begin(); it != replacements.end(); ++it) addStrings(out, "Prisms", it.key(), it.value());
    for (auto it = keystones.begin(); it != keystones.end(); ++it) addStrings(out, "Keystones", it.key(), it.value());
}

} // namespace

// --diagnostics: keep the order of --stat inert. Loading the build already gave us both kinds of line.
int diagnostics(const std::string& dataDir, const std::string& buildFile) {
    try {
        const tob::GameData data = tob::GameData::load(dataDir);
        const tob::BuildState b = tob::loadBuildFile(data, buildFile);
        for (const tob::LineReport& l : b.lines)
            if (!l.ok) coverage::reportUnsupported(std::cout, l);
        coverage::reportInert(std::cout, b);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "tob_coverage: " << e.what() << "\n";
        return 1;
    }
}

int reportBuild(const std::string& dataDir, const std::string& buildFile, const std::string& stat = {}) {
    const tob::GameData data = tob::GameData::load(dataDir);
    std::ifstream in(buildFile);
    if (!in && stat != "impact") throw std::runtime_error("cannot open " + buildFile);
    coverage::textReport(std::cout, data, nlohmann::json::parse(in), stat);
    return 0;
}

// --build <build.json> --json. Nothing is written to the standard output until the whole report is ready.
int jsonBuild(const std::string& dataDir, const std::string& buildFile) {
    try {
        std::ifstream in(buildFile);
        if (!in) throw std::runtime_error("cannot open " + buildFile);
        const nlohmann::json build = nlohmann::json::parse(in);
        const tob::GameData data = tob::GameData::load(dataDir);
        std::cout << coverage::dumpReport(coverage::buildReport(data, build, TOB_VERSION)) << "\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "tob_coverage: " << e.what() << "\n";
        return 1;
    }
}

// --serve. Only a data set that does not load ends it early; a bad request gets an error line (serve.h).
int serveBuilds(const std::string& dataDir) {
    try {
        const tob::GameData data = tob::GameData::load(dataDir);
        coverage::serve(data, std::cin, std::cout, TOB_VERSION);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "tob_coverage: " << e.what() << "\n";
        return 1;
    }
}

// --upgrades <request.json | -> [--threads <n>]: nothing is written to the standard output until the sets are found.
int upgrades(const std::string& dataDir, const std::string& requestFile, int threads) {
    try {
        std::ifstream file;
        if (requestFile != "-") {
            file.open(requestFile);
            if (!file) throw std::runtime_error("cannot open " + requestFile);
        }
        std::istream& in = requestFile == "-" ? std::cin : file;
        const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        const nlohmann::json request = coverage::parseUpgradeRequest(text);
        const tob::GameData data = tob::GameData::load(dataDir);
        std::cout << coverage::dumpReport(coverage::upgradeReport(data, request, threads, TOB_VERSION)) << "\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "tob_coverage: " << e.what() << "\n";
        return 1;
    }
}

// --threads <n>, 1 to 256; 0 for anything else.
int threadCount(const std::string& text) {
    if (text.empty() || text.size() > 3 || text.find_first_not_of("0123456789") != std::string::npos) return 0;
    const int n = std::stoi(text);
    return n <= 256 ? n : 0;
}

// --parse <lines.txt>: one line of text per row -> "status <tab> stats <tab> line" (status ok, inert or fail).
// Every field a line's numbers can end up in, for checks that change a number and look for a difference (--parse-all).
std::string allOf(const Mod& m) {
    std::string out = std::format(" {}={}:{:g} tags {}/{} types {} [{}]", m.stat, tob::toString(m.type), m.value, m.requiredTags, m.anyTags,
                                  m.damageTypes, m.group);
    for (const Condition& c : m.conditions) out += std::format(" if {}{}{}>={:g}", c.negate ? "not " : "", c.flag, c.var, c.atLeast);
    if (m.per)
        out += std::format(" per {} {:g} limit {:g} stacks {:g} steps {:g}{}", m.per->var, m.per->per, m.per->limit.value_or(-1.0),
                           m.per->maxStacks.value_or(-1.0), m.per->maxSteps.value_or(-1.0), m.per->multiplies ? " multiplies" : "");
    return out + std::format(" ({} {}) {:g} {:g} {:g} {:g} {:g} {:g}", m.skillScope, m.effectStat, m.critBuffSeconds, m.critBuffInterval,
                             m.castBuffSeconds, m.timedSeconds, m.timedCooldown, m.turnSeconds);
}

int parseLines(const std::string& path, bool vars = false, bool all = false) {
    std::ifstream in(path);
    std::string text;
    while (std::getline(in, text)) {
        if (text.empty()) continue;
        const ParseResult r = parseModLine(resolveRanges(text));
        std::string stats;
        for (const Mod& m : r.mods) stats += (stats.empty() ? "" : ",") + m.stat;
        if (vars) {   // what the line reads: "per:<var>", "var:<var>", "flag:<flag>"
            std::set<std::string> reads;
            for (const Mod& m : r.mods) {
                if (m.per) reads.insert("per:" + m.per->var);
                for (const Condition& k : m.conditions) reads.insert(k.var.empty() ? "flag:" + k.flag : "var:" + k.var);
            }
            for (const std::string& name : reads) stats += "|" + name;
        }
        if (all) {
            stats.clear();
            for (const Mod& m : r.mods) stats += allOf(m) + ";";
        }
        std::cout << (!r.ok ? "fail" : r.inert ? "inert" : "ok") << "\t" << (r.ok ? stats : r.error) << "\t" << text << "\n";
    }
    return 0;
}

// buildDps, the editors' hover what-ifs, skips the sheet (DpsOnly.h, 2026-11-11): its DPS must still be the full
// calculation's, to the last bit, and the full calculation must still fill the sheet. Checked for every build, pinned or
// not (one ctest per build, so they run in parallel; it was one test over every build, the suite's slowest).
bool buildDpsMatches(const tob::GameData& data, const nlohmann::json& build, const tob::SkillDpsResult& main,
                     const std::string& name) {
    if (main.sheet.empty()) {
        std::cout << name << ": the main skill's sheet is empty\n";
        return false;
    }
    const double hover = tob::buildDps(data, build), full = tob::calculateFullDps(data, build, &main).dps;
    if (hover == full) return true;
    std::cout << std::setprecision(17) << name << ": buildDps " << hover << " differs from the full calculation's " << full
              << "\n";
    return false;
}

// One build's DPS against its pinned value (relative 1e-9), and buildDps against the full calculation. 77 = no pinned
// value (ctest skips it) and buildDps matched.
int checkDps(const std::string& dataDir, const std::string& buildFile, const std::string& baselineFile) {
    std::ifstream in(baselineFile);
    const nlohmann::json pins = nlohmann::json::parse(in, nullptr, false);
    const std::string name = std::filesystem::path(buildFile).filename().string();
    std::ifstream buildIn(buildFile);
    const nlohmann::json build = nlohmann::json::parse(buildIn);
    const tob::GameData data = tob::GameData::load(dataDir);
    const tob::BuildState state = tob::loadBuild(data, build);
    const tob::SkillDpsResult main = tob::calculateMainSkillDps(state);
    const bool hoverOk = state.main.name.empty() || buildDpsMatches(data, build, main, name);
    if (!pins.is_object() || !pins.contains(name)) {
        std::cout << name << ": no pinned DPS in " << baselineFile << "\n";
        return hoverOk ? 77 : 1;
    }
    const double pinned = pins[name].get<double>();
    const bool same = std::abs(main.dps - pinned) <= std::abs(pinned) * 1e-9;
    std::cout << std::setprecision(17) << name << ": DPS " << main.dps << ", pinned " << pinned
              << (same ? "" : "  CHANGED") << "\n";
    return same && hoverOk ? 0 : 1;
}

// Every build in <data dir>/builds with its current DPS, written to the baseline file.
int pinDps(const std::string& dataDir, const std::string& baselineFile) {
    const tob::GameData data = tob::GameData::load(dataDir);
    nlohmann::json pins = nlohmann::json::object();
    for (const auto& e : std::filesystem::directory_iterator(std::filesystem::path(dataDir) / "builds"))
        if (e.path().extension() == ".json")
            pins[e.path().filename().string()] = tob::calculateMainSkillDps(tob::loadBuildFile(data, e.path().string())).dps;
    std::ofstream(baselineFile) << std::setprecision(17) << pins.dump(1) << "\n";
    std::cout << pins.size() << " builds pinned in " << baselineFile << "\n";
    return 0;
}

// --time [build.json]: what a hover's DPS (buildDps: load, main skill, ticked Full DPS skills) costs, in ms, per build
// (every build in <data dir>/builds when none is named); the best of a few runs of each step.
int timeBuilds(const std::string& dataDir, const std::string& only) {
    using Clock = std::chrono::steady_clock;
    const tob::GameData data = tob::GameData::load(dataDir);
    std::vector<std::filesystem::path> files;
    if (!only.empty()) files.push_back(only);
    else
        for (const auto& e : std::filesystem::directory_iterator(std::filesystem::path(dataDir) / "builds"))
            if (e.path().extension() == ".json") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    std::cout << "build\tload ms\tmain ms\tfull ms\ttotal ms\thover ms (buildDps)\n";
    for (const auto& file : files) {
        std::ifstream in(file);
        const nlohmann::json build = nlohmann::json::parse(in, nullptr, false);
        if (build.is_discarded()) continue;
        auto ms = [](Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        double load = 1e300, main = 1e300, full = 1e300, total = 1e300, hover = 1e300;
        try {
            for (int k = 0; k < 3; ++k) {
                const auto t0 = Clock::now();
                const tob::BuildState state = tob::loadBuild(data, build);
                const auto t1 = Clock::now();
                const tob::SkillDpsResult r = tob::calculateMainSkillDps(state);
                const auto t2 = Clock::now();
                (void)tob::calculateFullDps(data, build, &r);
                const auto t3 = Clock::now();
                load = std::min(load, ms(t0, t1));
                main = std::min(main, ms(t1, t2));
                full = std::min(full, ms(t2, t3));
                total = std::min(total, ms(t0, t3));
                const auto t4 = Clock::now();
                (void)tob::buildDps(data, build);
                hover = std::min(hover, ms(t4, Clock::now()));
            }
        } catch (const std::exception& e) {
            std::cout << file.filename().string() << "\tfailed: " << e.what() << "\n";
            continue;
        }
        std::cout << std::fixed << std::setprecision(1) << file.filename().string() << "\t" << load << "\t" << main << "\t"
                  << full << "\t" << total << "\t" << hover << "\n";
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc >= 3 && argc <= 4 && std::string(argv[2]) == "--time") return timeBuilds(argv[1], argc == 4 ? argv[3] : "");
#if defined(_WIN32) && defined(_DEBUG)
    // Failed asserts go to stderr and fail the run, not to a dialog on the owner's screen (the DPS pin tests run this).
    for (int type : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
        _CrtSetReportMode(type, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
        _CrtSetReportFile(type, _CRTDBG_FILE_STDERR);
    }
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    if (argc == 5 && std::string(argv[2]) == "--check-dps") return checkDps(argv[1], argv[3], argv[4]);
    if (argc == 4 && std::string(argv[2]) == "--pin-dps") return pinDps(argv[1], argv[3]);
    if (argc == 3 && std::string(argv[1]) == "--parse") return parseLines(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--parse-all") return parseLines(argv[2], false, true);
    if (argc == 3 && std::string(argv[1]) == "--parse-vars") return parseLines(argv[2], true);
    if (argc >= 3 && std::any_of(argv + 2, argv + argc, [](const char* a) { return std::string(a) == "--json"; })) {
        if (argc == 5 && std::string(argv[2]) == "--build" && std::string(argv[4]) == "--json") return jsonBuild(argv[1], argv[3]);
        std::cerr << "tob_coverage: use <data dir> --build <build.json> --json, with no other option (the JSON already holds "
                     "what --stat inert, all and sheet print)\n";
        return 2;
    }
    if (argc == 3 && std::string(argv[2]) == "--serve") return serveBuilds(argv[1]);
    if (argc == 4 && std::string(argv[2]) == "--upgrades") return upgrades(argv[1], argv[3], 1);
    if (argc == 6 && std::string(argv[2]) == "--upgrades" && std::string(argv[4]) == "--threads" && threadCount(argv[5]) > 0)
        return upgrades(argv[1], argv[3], threadCount(argv[5]));
    if (argc == 4 && std::string(argv[2]) == "--build") return reportBuild(argv[1], argv[3]);
    if (argc == 5 && std::string(argv[2]) == "--build" && std::string(argv[4]) == "--diagnostics")
        return diagnostics(argv[1], argv[3]);
    if (argc == 6 && std::string(argv[2]) == "--build" && std::string(argv[4]) == "--stat")
        return reportBuild(argv[1], argv[3], argv[5]);
    if (argc < 3 || std::string(argv[2]).starts_with("--")) {   // an unknown option is not an output file name
        std::cerr << "usage: tob_coverage <data dir> <output.md>\n"
                     "       tob_coverage <data dir> --build <build.json> [--stat <name> | --stat inert | --stat all | --stat sheet | --stat config]\n"
                     "       tob_coverage <data dir> --build <build.json> --diagnostics\n"
                     "       tob_coverage <data dir> --build <build.json> --json\n"
                     "       tob_coverage <data dir> --serve\n"
                     "       tob_coverage <data dir> --upgrades <request.json | -> [--threads <n>]\n";
        return 2;
    }
    const std::string dir = std::string(argv[1]) + "/json/";
    std::vector<Line> lines;
    collectSkills(readJson(dir + "skills.json"), lines);
    collectLegendaries(readJson(dir + "legendaries.json"), lines);
    collectBoards(readJson(dir + "talent_boards.json"), lines);
    collectTraits(readJson(dir + "hero_traits.json"), lines);
    collectGear(readJson(dir + "gear_types.json"), "Gear affixes", lines);
    collectGear(readJson(dir + "vorax.json"), "Vorax affixes", lines);
    collectCrafting(readJson(dir + "crafting.json"), lines);
    collectSlates(readJson(dir + "slates.json"), lines);
    collectPactspirits(readJson(dir + "pactspirits.json"), readJson(dir + "fates.json"), lines);
    collectFollowers(readJson(dir + "followers.json"), readJson(dir + "follower_mods.json"), readJson(dir + "module_affixes.json"), lines);
    collectPrisms(readJson(dir + "prisms.json"), readJson(dir + "keystones.json"), lines);
    {   // as the loader reads them
        const nlohmann::json keystones = readJson(dir + "keystones.json");
        std::vector<Line> parts;
        for (Line& line : lines) {
            if (parseModLine(resolveRanges(line.text)).ok) {
                parts.push_back(std::move(line));
                continue;
            }
            for (std::string& part : loaderParts(line.text, keystones)) parts.push_back({line.category, line.source, std::move(part)});
        }
        lines = std::move(parts);
    }
    // The same wording in one source group counts once (gear tiers and memory pools repeat it).
    {
        std::set<std::pair<std::string, std::string>> seen;
        std::erase_if(lines, [&](const Line& l) { return !seen.insert({l.category, l.text}).second; });
    }

    struct Tally {
        int total = 0, effect = 0, unused = 0, inert = 0, failed = 0;
    };
    std::map<std::string, Tally> byCategory;
    struct Gap {
        int count = 0;
        std::string example, source, error;
        std::set<std::string> categories;
    };
    std::map<std::string, Gap> gaps;
    std::map<std::string, int> unusedStats;

    for (const Line& line : lines) {
        if (normalizeText(line.text).empty()) continue;
        // tlidb shows rolled values as ranges everywhere ("+(16–19)%"); parse the top of the range.
        ParseResult r = parseModLine(resolveRanges(line.text));
        Tally& t = byCategory[line.category];
        ++t.total;
        if (!r.ok) {
            ++t.failed;
            Gap& g = gaps[shapeOf(line.text)];
            if (g.count++ == 0) {
                g.example = line.text;
                g.source = line.source;
                g.error = r.error;
            }
            g.categories.insert(line.category);
        } else if (r.inert) {
            ++t.inert;
        } else if (std::any_of(r.mods.begin(), r.mods.end(), [](const Mod& m) { return isModelledStat(m.stat); })) {
            ++t.effect;
        } else {
            ++t.unused;
            for (const Mod& m : r.mods) ++unusedStats[m.stat];
        }
    }

    std::vector<std::pair<std::string, Gap>> ranked(gaps.begin(), gaps.end());
    std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.second.count > b.second.count; });

    std::ofstream md(argv[2]);
    Tally all;
    md << "# Parser coverage report\n\n"
       << "Generated by `tools/coverage` from the scraped tlidb data in `data/json`. "
          "\"Modelled\" lines change the DPS calculation; \"parsed, not modelled\" lines are understood but feed a "
          "mechanic the calculator does not use yet; \"no DPS effect\" lines are recognised as defensive or descriptive; "
          "\"unsupported\" lines need a new parser pattern or mechanic.\n\n"
       << "| Source | Lines | Modelled | Parsed, not modelled | No DPS effect | Unsupported | Recognised |\n|---|---:|---:|---:|---:|---:|---:|\n";
    for (const auto& [cat, t] : byCategory) {
        md << "| " << cat << " | " << t.total << " | " << t.effect << " | " << t.unused << " | " << t.inert << " | " << t.failed << " | "
           << (t.total ? 100 * (t.total - t.failed) / t.total : 0) << "% |\n";
        all.total += t.total;
        all.effect += t.effect;
        all.unused += t.unused;
        all.inert += t.inert;
        all.failed += t.failed;
    }
    md << "| **Total** | " << all.total << " | " << all.effect << " | " << all.unused << " | " << all.inert << " | " << all.failed << " | **"
       << (all.total ? 100 * (all.total - all.failed) / all.total : 0) << "%** |\n\n";

    md << "## Parsed but not modelled yet (by stat)\n\n| Stat | Lines |\n|---|---:|\n";
    std::vector<std::pair<std::string, int>> unusedRanked(unusedStats.begin(), unusedStats.end());
    std::sort(unusedRanked.begin(), unusedRanked.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    for (const auto& [stat, n] : unusedRanked) md << "| " << stat << " | " << n << " |\n";
    md << "\n";

    md << "## Unsupported wordings, most common first\n\n"
       << ranked.size() << " distinct wordings (numbers replaced by `#`).\n\n"
       << "| # | Lines | Wording | Example (source) | Where |\n|---:|---:|---|---|---|\n";
    int rank = 0;
    for (const auto& [shape, g] : ranked) {
        std::string where;
        for (const auto& c : g.categories) where += (where.empty() ? "" : ", ") + c;
        auto esc = [](std::string s) {
            for (std::size_t p = 0; (p = s.find('|', p)) != std::string::npos; p += 2) s.replace(p, 1, "\\|");
            return s;
        };
        md << "| " << ++rank << " | " << g.count << " | `" << esc(shape) << "` | " << esc(g.example) << " (" << esc(g.source)
           << ") | " << where << " |\n";
    }
    std::cout << "lines " << all.total << ", modelled " << all.effect << ", parsed not modelled " << all.unused << ", no DPS effect " << all.inert << ", unsupported "
              << all.failed << " (" << ranked.size() << " wordings) -> " << argv[2] << "\n";
    return 0;
}
