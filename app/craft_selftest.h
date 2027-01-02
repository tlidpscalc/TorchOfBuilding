#pragma once
// The Crafter self-check, in areas (2026-12-22): one file each (craft_selftest_<area>.cpp), so an edit compiles its area
// alone, and an area can be run on its own (tob_craft_selftest data slates hero). An area needs nothing from another:
// each reads its own copies of the builds. A new check goes in its area's file; a new area is declared here and named in
// kAreas (craft_selftest.cpp); tools\check.ps1 -Full then runs it too (its last self-check step takes every area the
// others do not name).
#include "CraftDialog.h"
#include "Editors.h"

#include "tob/GameData.h"

#include <QApplication>
#include <QString>

#include <filesystem>
#include <string>

struct Selftest {
    std::filesystem::path dataDir;         // the data folder
    std::filesystem::path json;            // its json
    std::filesystem::path priceCheckLog;   // tests/gamelog/price_checks.log, beside the data folder
    CraftData data;
    tob::GameData game;
    QString iconDir;          // the game pictures' folder
    double yougaDps = 0.0;    // the Youga reference build's main skill (youga_ultimate_one.json), as saved
};

// Prints one check's result; a failed one makes the run exit non-zero.
void check(bool ok, const std::string& what);
// The same for a check on the game's pictures: skipped with a note where they were not downloaded.
void checkPicture(bool ok, const std::string& what);

// A build's main skill DPS by the full calculation (here, so an area that wants only this number is not compiled again
// with every edit of tob/Build.h and tob/SkillDps.h).
double mainSkillDps(const tob::GameData& game, const nlohmann::json& build);

nlohmann::json readJson(const std::filesystem::path& p);
// A dev switch's value (an environment variable), or nullptr when it is not set.
const char* env(const char* name);
// The item the Crafter makes of a craft block, with its lines printed.
nlohmann::json craft(const CraftData& data, const char* slot, const nlohmann::json& craftBlock);
bool hasLine(const nlohmann::json& item, const std::string& text);

// The areas.
void selftestGear(const Selftest& self);
void selftestMods(const Selftest& self);
void selftestMoreMods(const Selftest& self);
void selftestUndo(const Selftest& self);
void selftestSkills(const Selftest& self);
void selftestHero(const Selftest& self);
void selftestTalents(const Selftest& self);
void selftestSlates(const Selftest& self);
void selftestPacts(const Selftest& self);
void selftestImport(const Selftest& self);
void selftestPrices(const Selftest& self);
void selftestBuilds(const Selftest& self);
void selftestSeason(const Selftest& self);
void selftestUpgrades(const Selftest& self);
void selftestUpgradeItems(const Selftest& self);
void selftestUpgradeItems2(const Selftest& self);
void selftestMoreUpgrades(const Selftest& self);
void selftestMoreItems(const Selftest& self);
void selftestKeywords(const Selftest& self);
