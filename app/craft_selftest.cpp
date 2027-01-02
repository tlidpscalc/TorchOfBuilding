// The Crafter self-check: headless checks of the crafting windows, the tabs and the game-log import, in areas
// (craft_selftest.h). Run with QT_QPA_PLATFORM=offscreen: tob_craft_selftest <data folder> [area ...]; no area named runs
// them all, "--but <area> ..." all but those. Exits non-zero on a failed check (2: no such area). This file has main()
// and what the areas share.
#include "craft_selftest.h"
#include "Preferences.h"

#include "FollowerEditor.h"
#include "GameImages.h"
#include "HeroEditor.h"
#include "KeywordNames.h"
#include "Keywords.h"
#include "PactEditor.h"
#include "SkillBoard.h"

#include "tob/Build.h"
#include "tob/SkillDps.h"

#include <QDir>
#include <QElapsedTimer>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <vector>

#ifdef _WIN32
#include <crtdbg.h>
#include <stdlib.h>
#endif

namespace {

int failures = 0;

// The tables the app adds to tlidb's (MainWindow): the owner's hand-kept ones, the game's memory base stats and the
// legendary lines' lower tiers.
void addExtraTables(CraftData& data, const std::filesystem::path& json) {
    data.crafting["memory_tiers_owner"] = readJson(json / "memory_tiers_owner.json");
    data.crafting["hero_tree_layouts_owner"] = readJson(json / "hero_tree_layouts_owner.json");
    data.crafting["hero_shorthand_owner"] = readJson(json / "hero_shorthand_owner.json");
    data.crafting["memory_base_stats"] = readJson(json / "memory_base_stats.json");
    addLegendaryTiers(data.legendaries, readJson(json / "legendary_tiers.json"));
    addAffixTiers(data.gearTypes, readJson(json / "affix_tiers.json"));
    data.affixStats = readJson(json / "affix_stats.json");
}

// The game pictures (data/icons) are the game's art and kept out of git, so a git worktree has none: TOB_ICON_DIR
// names the folder to read them from instead (tools\check.ps1 -Full passes the main checkout's; owner, 2026-11-09).
// The picture checks run where the scraper's "images" are (icons/talents) and are skipped with a note elsewhere.
bool havePictures = false;

QString loadPictures(const QString& dataDir) {
    const QString given = qEnvironmentVariable("TOB_ICON_DIR");
    const QString dir = given.isEmpty() ? QDir(dataDir).filePath("icons") : given;
    loadGameImages(dataDir, dir);
    havePictures = QDir(dir).exists("talents");
    if (!havePictures)
        std::cout << "  note: no game pictures in " << QDir::toNativeSeparators(dir).toStdString() << ", so the picture checks are skipped"
                  << std::endl;
    return dir;
}

} // namespace

double mainSkillDps(const tob::GameData& game, const nlohmann::json& build) {
    return tob::calculateMainSkillDps(tob::loadBuild(game, build)).dps;
}

nlohmann::json readJson(const std::filesystem::path& p) {
    std::ifstream in(p);
    return nlohmann::json::parse(in);
}

// A dev switch's value (an environment variable), or nullptr when it is not set. Read through Qt, which has no CRT
// deprecation warning; each value stays alive for the run.
const char* env(const char* name) {
    static std::map<std::string, QByteArray> values;
    if (!qEnvironmentVariableIsSet(name)) return nullptr;
    return values.try_emplace(name, qgetenv(name)).first->second.constData();   // a second read keeps the first one's pointer good
}

void check(bool ok, const std::string& what) {
    std::cout << (ok ? "  ok   " : "  FAIL ") << what << std::endl;
    failures += ok ? 0 : 1;
}

void checkPicture(bool ok, const std::string& what) {
    if (havePictures) check(ok, what);
    else std::cout << "  skip " << what << std::endl;
}

nlohmann::json craft(const CraftData& data, const char* slot, const nlohmann::json& craftBlock) {
    CraftDialog dialog(data, slot, {{"slot", slot}, {"name", "x"}, {"lines", nlohmann::json::array()}, {"craft", craftBlock}});
    nlohmann::json item = dialog.item();
    std::cout << slot << ": " << item.value("name", "") << "\n";
    for (const auto& l : item["lines"]) std::cout << "    " << l.get<std::string>() << "\n";
    return item;
}

bool hasLine(const nlohmann::json& item, const std::string& text) {
    for (const auto& l : item["lines"])
        if (l.get<std::string>() == text) return true;
    return false;
}

namespace {

struct Area {
    const char* name;
    void (*run)(const Selftest&);
};
constexpr Area kAreas[] = {{"gear", selftestGear},       {"mods", selftestMods},     {"moremods", selftestMoreMods},
                           {"undo", selftestUndo},       {"skills", selftestSkills}, {"hero", selftestHero},
                           {"talents", selftestTalents}, {"slates", selftestSlates}, {"pacts", selftestPacts},
                           {"import", selftestImport},   {"prices", selftestPrices}, {"builds", selftestBuilds},
                           {"season", selftestSeason},
                           {"upgrades", selftestUpgrades},
                           {"upgradeitems", selftestUpgradeItems}, {"upgradeitems2", selftestUpgradeItems2},
                           {"moreupgrades", selftestMoreUpgrades},
                           {"moreitems", selftestMoreItems},
                           {"keywords", selftestKeywords}};

// The areas named after the data folder; after "--but", every area but those; none named, all of them. A name that is no
// area is refused: it would check nothing.
std::vector<Area> areasToRun(int argc, char* argv[]) {
    const bool but = argc > 2 && std::string(argv[2]) == "--but";
    std::vector<Area> named, others;
    for (int i = but ? 3 : 2; i < argc; ++i) {
        const auto a = std::find_if(std::begin(kAreas), std::end(kAreas), [&](const Area& k) { return std::string(k.name) == argv[i]; });
        if (a == std::end(kAreas)) {
            std::cout << "no area \"" << argv[i] << "\"; the areas are:";
            for (const Area& k : kAreas) std::cout << " " << k.name;
            std::cout << std::endl;
            return {};
        }
        named.push_back(*a);
    }
    if (!named.empty() && !but) return named;
    for (const Area& k : kAreas)
        if (std::none_of(named.begin(), named.end(), [&](const Area& n) { return n.run == k.run; })) others.push_back(k);
    return others;
}

CraftData loadCraftData(const std::filesystem::path& json) {
    CraftData data{readJson(json / "gear_types.json"), readJson(json / "vorax.json"), readJson(json / "crafting.json"),
                   readJson(json / "legendaries.json"), readJson(json / "prisms.json"), readJson(json / "slates.json"),
                   readJson(json / "pactspirits.json"), readJson(json / "fates.json"),
                   {{"letters", readJson(json / "followers.json")}, {"mods", readJson(json / "follower_mods.json")}},
                   std::filesystem::exists(json / "item_ids.json") ? readJson(json / "item_ids.json") : nlohmann::json()};
    addExtraTables(data, json);
    if (data.itemIds.is_object()) data.itemIds["heroes"] = readJson(json / "hero_ids_owner.json").value("heroes", nlohmann::json::object());
    return data;
}

// tob_craft_selftest <data> --resolve <build.json>: writes the lines the editors derive from a build's choices (crafted
// items, Pactspirit Fates) back into it, for build files written by hand or converted from custom lines.
int resolveBuild(const CraftData& data, const std::filesystem::path& json, const char* path) {
    nlohmann::json build = readJson(path);
    for (auto& it : build["items"])
        if (it.contains("craft")) {
            CraftDialog dialog(data, QString::fromStdString(it.value("slot", "")), it);
            const nlohmann::json resolved = dialog.item();
            for (const char* key : {"lines", "name", "craft"}) it[key] = resolved[key];
        }
    PactEditor::writeLines(build, data.pactspirits, data.fates);
    FollowerEditor::writeLines(build, data.followers, readJson(json / "skills.json"));
    std::ofstream(path) << build.dump(1) << '\n';
    std::printf("resolved %s\n", path);
    return 0;
}

// Headless runs: debug asserts and abort() report on stderr instead of opening a dialog that never closes.
void reportToStderr() {
#ifdef _WIN32
    for (int type : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
        _CrtSetReportMode(type, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(type, _CRTDBG_FILE_STDERR);
    }
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
}

} // namespace

int main(int argc, char* argv[]) {
    reportToStderr();
    QApplication app(argc, argv);
    prefs::readDecimalPoints();
    const std::filesystem::path dataDir = argc > 1 ? argv[1] : "data";
    const std::filesystem::path json = dataDir / "json";
    const bool resolve = argc > 3 && std::string(argv[2]) == "--resolve";
    const std::vector<Area> areas = resolve ? std::vector<Area>() : areasToRun(argc, argv);
    if (areas.empty() && !resolve) return 2;

    CraftData data = loadCraftData(json);
    const QString iconDir = loadPictures(QString::fromStdString(dataDir.string()));
    if (resolve) return resolveBuild(data, json, argv[3]);
    setSkillIconDir(iconDir);
    HeroEditor::setBaseStatTable(data.crafting["memory_base_stats"]);
    Selftest self{dataDir, json, dataDir / ".." / "tests" / "gamelog" / "price_checks.log", std::move(data),
               tob::GameData::load(dataDir.string()), iconDir};
    const QString folder = QString::fromStdString(dataDir.string());
    keywords::load(folder, gameNames(self.game, self.data, folder));
    self.yougaDps = mainSkillDps(self.game, readJson(dataDir / "builds" / "youga_ultimate_one.json"));

    for (const Area& a : areas) {
        std::cout << "== " << a.name << std::endl;
        QElapsedTimer clock;
        clock.start();
        a.run(self);
        std::printf("== %s: %.1f s\n", a.name, clock.elapsed() / 1000.0);
        std::fflush(stdout);
    }
    std::cout << (failures ? "FAILED" : "all passed") << "\n";
    return failures ? 1 : 0;
}
