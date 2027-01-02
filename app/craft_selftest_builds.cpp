// The Crafter self-check, area "builds" (craft_selftest.h).
// Whole builds: every build file through all the tabs, loadouts, share codes.
#include "craft_selftest.h"

#include "FollowerEditor.h"
#include "HeroEditor.h"
#include "LoadoutBar.h"
#include "NameIds.h"
#include "PactEditor.h"
#include "Preferences.h"
#include "ShareCode.h"
#include "ShareIds.h"
#include "SeasonData.h"
#include "SlateEditor.h"
#include "TalentEditor.h"
#include "Theme.h"
#include "UpgradesPage.h"

#include "tob/Loadouts.h"
#include "tob/Upgrades.h"

#include <QComboBox>
#include <QTableWidget>

#include <cmath>
#include <chrono>
#include <clocale>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iostream>

namespace {

bool shareCodeChecksLength();

// A valid code holding no build field (another tool's own payload) is refused; a new build's fields are enough.
bool shareCodeNeedsBuildFields() {
    return !sharecode::decode(sharecode::encode({{"name", "x"}})) &&
           sharecode::decode(sharecode::encode({{"skills", nlohmann::json::object()}})).has_value() && shareCodeChecksLength();
}

// A code whose 4-byte declared length is wrong (too short, too long, over 16 MB) is refused; so is one over 256K
// characters. TLI Companion's reader refuses these too (2026-12-03).
// A shared code carries the app's DPS and a stat summary for each loadout ("reported", for sites that show it);
// opening it drops them.
bool shareCodeIds(const tob::GameData& game, const std::filesystem::path& json);

// Each line's section (TLI Companion's request, 2026-12-09): a weapon's base stats are "base", a fixed-number affix
// (T8 Cold, "Adds 2 - 2 ...", no values) still has its place; an item the Crafter does not give back gets null.
bool shareCodeSections(const CraftData& data) {
    const nlohmann::json sword = craft(data, "Main Hand",
                                       {{"kind", "crafted"}, {"type", "One-Handed Sword"}, {"base", "Rusted Bronze Sword"},
                                        {"prefixes", {{{"family", 1060602}, {"tier", "8"}, {"values", nlohmann::json::array()}}}},
                                        {"suffixes", {{{"family", 1100600}, {"tier", "0"}, {"values", {35}}}}}});
    const auto place = [](const char* section, int at) { return nlohmann::json{{"section", section}, {"at", at}}; };
    const nlohmann::json want = {place("base", 0), place("base", 1), place("base", 2), place("prefix", 0), place("suffix", 0)};
    const nlohmann::json amulet = craft(data, "Amulet", {{"kind", "legendary"}, {"legendary", {{"name", "Immolating World"}}}});
    const nlohmann::json legendary = craftLineSections(data, amulet);
    nlohmann::json changed = sword;
    changed["lines"][0] = "7 - 7 Physical Damage";
    std::printf("    sword sections: %s\n    amulet sections: %s\n", craftLineSections(data, sword).dump().c_str(), legendary.dump().c_str());
    return sword["lines"].size() == 5 && sword["lines"][3] == "Adds 2 - 2 Cold Damage to the gear" &&
           craftLineSections(data, sword) == want && legendary.size() == amulet["lines"].size() && !legendary.empty() &&
           legendary.back()["section"] != "base" && craftLineSections(data, changed).is_null() &&
           craftLineSections(data, {{"slot", "Ring 1"}, {"lines", {"+1 x"}}}).is_null();
}

bool shareCodeReports(const CraftData& data, const tob::GameData& game, const nlohmann::json& build, const std::filesystem::path& json) {
    if (!shareCodeIds(game, json) || !shareCodeSections(data)) return false;
    const QString code = sharecode::encode(sharecode::withReport(game, build, "check"));
    const auto kept = sharecode::decode(code, true);
    const auto opened = sharecode::decode(code);
    if (!kept || !opened || *opened != build) return false;
    const nlohmann::json& r = (*kept)["reported"];
    const auto& list = r.value("loadouts", nlohmann::json::array());
    const double dps = tob::buildDps(game, build);
    std::printf("    share code report: %s\n", r.dump().c_str());
    return r.value("app", "") == "check" && r.value("active", -1) == tob::activeLoadout(build) &&
           list.size() == tob::loadoutNames(build).size() && !list.empty() &&
           std::abs(list[static_cast<std::size_t>(r.value("active", 0))].value("dps", 0.0) - dps) <= 1.0 && dps > 0.0 &&
           list[0]["summary"]["defence"].value("life", 0.0) > 0.0 && !list[0]["summary"]["skills"].empty() &&
           list[0]["summary"]["character"].value("intelligence", 0.0) > 0.0;
}

// A shared code's "ids" (TLI Companion's request, 2026-12-06): the ids a name or text gives exactly, null where it
// gives none or several. Every talent the id table lists comes back as its own id from its board and cell.
bool shareCodeIds(const tob::GameData& game, const std::filesystem::path& json) {
    const shareids::IdIndex index(game, json);
    const nlohmann::json build = {
        {"traits", {{"tree", "Licorice_Note"}, {"nodes", {{{"name", "Licorice Note"}, {"level", 1}}, {{"name", "No Such Trait"}}}}}},
        {"skills", {{"active", {{{"name", "Frost Spike"}, {"supports", {{{"name", "Hyper Metabolism"}}, nullptr}}}, nullptr}},
                    {"passive", nlohmann::json::array()}}},
        {"pactspirits", {{{"name", "Elixir Fairies"}, {"fates", {{"2", {{"name", "Micro Fate: Intelligence"}}}}}}, nullptr}},
        {"talents", {{{"board", "Ronin"}, {"core", {"Tradeoff"}}, {"nodes", {{6, 2, 1}, {0, 0, 0}}}}}},
        {"slates", {{{"kind", "legendary"}, {"mods", {{{"god", "Ronin"}, {"text", "Shadow Quantity +1(Max Active Divinity: 1)"}},
                                                    {{"god", "Ronin"}, {"text", "No such talent"}}}}},
                    {{"kind", "sparks"}}}},
        {"items", {{{"slot", "Amulet"}, {"name", "x"}, {"craft", {{"kind", "legendary"}, {"legendary", {{"name", "Immolating World"}}}}},
                    {"lines", {"+24 Intelligence", "Replaces the Main Skill with Lv. 23 True Flame Immolation",
                               "+7% additional Cold Damage for each stack of Tenacity Blessing. Stacks up to 8 time(s)", "Not a line"}}},
                   {{"slot", "Main Hand"}, {"name", "x"},
                    {"craft", {{"kind", "crafted"}, {"base", "Headless Cleric Wand"},
                               {"prefixes", {{{"family", 1403206}, {"tier", "2"}}, {{"family", 1403206}, {"tier", "0+"}}}},
                               {"suffixes", {{{"tier", "1"}}}}}}}}}};
    const nlohmann::json ids = index.loadoutIds(build);
    std::printf("    share code ids: %s\n", ids.dump().c_str());
    const nlohmann::json want = {
        {"hero", 18001},
        {"traits", {nullptr, nullptr}},
        {"skills", {{"active", {{{"id", 7054}, {"supports", {7614, nullptr}}}, nullptr}}, {"passive", nlohmann::json::array()}}},
        {"pactspirits", {{{"id", 19230}, {"fates", {{"2", 100350009}}}}, nullptr}},
        {"talents", {{{"board", 42}, {"core", {42001200}}, {"nodes", {{6, 2, 42070300}}}}}},
        {"slates", {{{"talents", {42070300, nullptr}}}, nullptr}},
        {"items", {{{"slot", "Amulet"}, {"base", 4537}, {"legendary", 113287}, {"lines", {650005, 51528710, 51528741, nullptr}}},
                   {{"slot", "Main Hand"}, {"base", ids["items"][1]["base"]}, {"legendary", nullptr},
                    {"prefixes", {140320602, 140320680}}, {"suffixes", {nullptr}}}}}};
    nlohmann::json got = ids;
    got["traits"][0] = nullptr;   // checked below against the tree itself
    const nlohmann::json* tree = game.traitTree("Licorice_Note");
    bool trait = false;
    for (const auto& n : tree ? (*tree)["nodes"] : nlohmann::json::array())
        trait = trait || (n.value("name", "") == "Licorice Note" && ids["traits"][0] == n["id"]);
    // Every talent: a page with it allocated gives its id back (a Prophecy of Revelation version on the fourth page).
    const nlohmann::json table = readJson(json / "item_ids.json").value("talents", nlohmann::json::object());
    int wrong = 0;
    for (const auto& [id, t] : table.items()) {
        if (t.value("kind", "") == "core") continue;
        const bool prophecy = t.value("prophecy", false);
        nlohmann::json page = {{"talents", nlohmann::json::array()}};
        if (prophecy) page["traits"] = {{"nodes", {{{"name", "Prophecy of Revelation"}}}}};
        for (int i = prophecy ? 0 : 3; i < 4; ++i)
            page["talents"].push_back({{"board", t["slug"]}, {"nodes", {{t["col"], t["row"], 1}}}});
        if (page["talents"].back()["nodes"].size() != 1 ||
            index.loadoutIds(page)["talents"].back()["nodes"][0][2] != std::stoll(id))
            ++wrong;
    }
    std::printf("    talent ids: %zu in the table, %d not given back\n", table.size(), wrong);
    // How much of the saved builds' gear the ids cover (printed only).
    int lines = 0, lineIds = 0;
    for (const auto& f : std::filesystem::directory_iterator(json.parent_path() / "builds"))
        if (f.path().extension() == ".json") try {
                const nlohmann::json shared = index.loadoutIds(readJson(f.path()));
                for (const auto& item : shared["items"])
                    for (const char* part : {"prefixes", "suffixes", "lines"})
                        for (const auto& id : item.value(part, nlohmann::json::array())) ++lines, lineIds += id.is_null() ? 0 : 1;
            } catch (const std::exception&) {
            }
    std::printf("    gear line ids in data/builds: %d of %d\n", lineIds, lines);
    return got == want && trait && !table.empty() && wrong == 0 && !ids["items"][1]["base"].is_null();
}

bool shareCodeChecksLength() {
    const QString good = sharecode::encode({{"skills", nlohmann::json::object()}});
    const auto withLength = [&](quint32 n) {
        QByteArray raw = QByteArray::fromBase64(good.mid(5).toLatin1(), QByteArray::Base64UrlEncoding);
        for (int i = 0; i < 4; ++i) raw[i] = static_cast<char>((n >> (24 - 8 * i)) & 0xFF);
        return "TOB1:" + QString::fromLatin1(raw.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    };
    return sharecode::decode(good) && !sharecode::decode(withLength(5)) && !sharecode::decode(withLength(1000)) &&
           !sharecode::decode(withLength(17u * 1024 * 1024)) && !sharecode::decode(withLength(0x7FFFFFFF)) &&
           !sharecode::decode(good + QString(256 * 1024, 'A'));
}

// Build Loadouts (owner, 2026-11-22): the bar's drop-down and Edit Loadouts, with the build going through the editors
// as the window's does after each switch (they must keep the slates' and prisms' uids), and the DPS off the UI thread.
void checkLoadoutBar(const tob::GameData& game, const CraftData& data, const nlohmann::json& mia) {
    nlohmann::json build = mia;
    GearEditor gear(data);
    SlateEditor slates(data.slates);
    TalentEditor talents(game.boards, data.prisms);
    HeroEditor hero(game.traits, data.crafting);
    PactEditor pacts(data.pactspirits, data.fates);
    auto load = [&] {
        hero.setBuild(&build);
        talents.setBuild(&build);
        slates.setBuild(&build);
        pacts.setBuild(&build);
        gear.setBuild(&build);
    };
    load();
    const nlohmann::json loaded = build;   // as the editors leave it
    const double dps = tob::buildDps(game, loaded);
    LoadoutBar bar;
    bar.setDpsFunction([&game](const nlohmann::json& b) { return tob::buildDps(game, b); });
    int steps = 0;
    QObject::connect(&bar, &LoadoutBar::wantsBuild, [&] { bar.setBuild(build); });
    QObject::connect(&bar, &LoadoutBar::changeRequested, [&](const nlohmann::json& b) {
        build = b;
        load();
        bar.setBuild(build);
        ++steps;
    });
    bar.setBuild(build);
    bar.waitForDps();
    QComboBox* picker = bar.picker();
    check(picker->count() == 3 && picker->itemText(0).startsWith("Default  -  ") && picker->itemText(2) == "Edit Loadouts..." &&
              bar.dps()[0] && std::abs(*bar.dps()[0] - dps) <= dps * 1e-9,
          "a build without loadouts shows Default with its Full DPS, then Edit Loadouts...");

    bar.addNew(false);   // an empty one: nothing worn, the slates in the inventory
    int onBoard = 0;
    for (const auto& s : build["slates"]) onBoard += s.contains("cell");
    check(steps == 1 && bar.count() == 2 && bar.active() == 1 && build["equipped"].empty() && onBoard == 0 &&
              build["inventory"].size() == loaded["inventory"].size() && build["slates"].size() == loaded["slates"].size(),
          "New Empty wears nothing and keeps every item and slate in the inventories");
    bar.switchTo(0);
    bool placed = true;
    for (std::size_t i = 0; i < loaded["slates"].size(); ++i)
        for (const char* key : {"cell", "rotation", "flip"})
            placed = placed && loaded["slates"][i].value(key, nlohmann::json()) == build["slates"][i].value(key, nlohmann::json());
    nlohmann::json pages = build["talents"];   // the prism and Inverse Image are back, with the uid they were given
    for (auto& page : pages)
        for (const char* key : {"prism", "inverse"})
            if (page.contains(key)) page[key].erase("uid");
    check(build["equipped"] == loaded["equipped"] && build["items"] == loaded["items"] && placed &&
              build["pactspirits"] == loaded["pactspirits"] && pages == loaded["talents"],
          "switching back through the editors wears and places everything as before");
    bar.addNew(true);   // Default, Loadout, Default copy*
    bar.waitForDps();
    const auto all = bar.dps();
    check(bar.count() == 3 && all.size() == 3 && all[0] && all[1] && all[2] && std::abs(*all[0] - dps) <= dps * 1e-9 &&
              *all[1] == 0.0 && std::abs(*all[2] - dps) <= dps * 1e-9,
          "each loadout's Full DPS is worked out (a copy's is the build's, an empty one's 0)");
    check(std::abs(tob::buildDps(game, build) - dps) <= dps * 1e-9, "the copy's DPS as the window works it out");

    // A version on screen with loadouts of its own, over those of the build that waits (two, the second worn).
    {
        const int before = steps;
        int back = -1;
        const auto link = QObject::connect(&bar, &LoadoutBar::ownPicked, [&](int i) { back = i; });
        bar.setVersions({{"A", 1e12}, {"B\nlong", 2e12}}, 1, tob::addLoadout(loaded, "Boss", true));
        QStringList rows;
        for (int i = 0; i < picker->count(); ++i) rows << picker->itemText(i).section("  -  ", 0, 0);
        check(rows == QStringList{"Snapshots (read-only)", "A", "B long: Default", "B long: Loadout", "B long: Default copy", "", "Build Loadouts", "Default", "Boss", "", "Edit Loadouts..."} &&
                  picker->currentIndex() == 4,
              "a version's own loadouts are listed by its name, the build's under them");
        emit picker->activated(3);
        check(bar.active() == 1 && steps == before + 1 && back == -1, "one of the version's loadouts is looked at");
        emit picker->activated(8);
        check(back == 1 && steps == before + 1, "one of the build's asks to go back to it");
        QObject::disconnect(link);
        bar.setVersions({});
        bar.switchTo(2);
        bar.waitForDps();
        steps = before;
    }

    LoadoutDialog* dialog = nullptr;
    emit picker->activated(picker->count() - 1);   // Edit Loadouts...
    for (QWidget* w : QApplication::topLevelWidgets())
        if (auto* d = qobject_cast<LoadoutDialog*>(w); d && d->isVisible()) dialog = d;
    QTableWidget* table = dialog ? dialog->table() : nullptr;
    check(dialog && table->rowCount() == 3 && bar.active() == 2 && picker->currentIndex() == 2,
          "Edit Loadouts... opens the loadouts window and leaves the drop-down on the active one");
    if (table) {
        std::printf("    Edit Loadouts:\n");
        for (int r = 0; r < table->rowCount(); ++r)
            std::printf("      %s | %s | %s | %s\n", qPrintable(table->item(r, 0)->text()), qPrintable(table->item(r, 1)->text()),
                        qPrintable(table->item(r, 2)->text()), qPrintable(table->item(r, 3)->text()));
        check(table->item(2, 2)->text() == "Active" && table->item(0, 3)->text() == "The same" &&
                  table->item(1, 2)->text().startsWith("-100.00%") && table->item(1, 3)->text().contains("gear") &&
                  table->item(1, 3)->text().contains("slates"),
              "Edit Loadouts shows each one's DPS change against the active one and what differs");
        table->item(1, 0)->setText("Bare");   // renamed in its cell
        check(tob::loadoutNames(build)[1] == "Bare" && table->item(1, 0)->text() == "Bare", "renaming a loadout in its cell");
        if (const char* shot = env("TOB_LOADOUT_SHOT")) {
            QApplication::processEvents();
            dialog->grab().save(shot);
        }
    }
    bar.move(2, 0);   // Default copy*, Default, Bare
    check(tob::loadoutNames(build) == std::vector<std::string>{"Default copy", "Default", "Bare"} && bar.active() == 0,
          "moving a loadout keeps the active one active");
    bar.cycle(-1);
    check(bar.active() == 2, "the previous loadout from the first is the last");
    bar.remove(2);   // the active one: the one before it becomes active
    check(bar.count() == 2 && bar.active() == 1 && build["inventory"].size() == loaded["inventory"].size() &&
              build["slates"].size() == loaded["slates"].size() && build["equipped"] == loaded["equipped"],
          "deleting a loadout keeps every item and slate");
    if (dialog) dialog->hide();
}

// Share codes: a build survives the round trip, line breaks in a pasted code are ignored, junk is refused.
void checkShareCodes(const Selftest& self) {
    const CraftData& data = self.data;
    const tob::GameData& game = self.game;
    const std::filesystem::path& json = self.json;
    const nlohmann::json myth = readJson(self.dataDir / "builds" / "youga_myth_test.json");
    const QString code = sharecode::encode(myth);
    QString wrapped = code;
    for (qsizetype i = 80; i < wrapped.size(); i += 81) wrapped.insert(i, '\n');
    const auto back = sharecode::decode("  " + wrapped + "\n");
    std::printf("    share code: %lld characters (build file %zu)\n", static_cast<long long>(code.size()), myth.dump(1).size());
    check(code.startsWith("TOB1:") && back && *back == myth && !sharecode::decode("TOB1:not-a-build") &&
              !sharecode::decode("hello") && shareCodeNeedsBuildFields() && shareCodeReports(data, game, myth, json),
          "share codes round-trip a build and refuse anything else (no build field, a wrong declared length, too long)");
}

// Every tab on one build, in the main window's order, as the app loads it: the DPS stays the same.
void checkEveryTab(const Selftest& self) {
    const CraftData& data = self.data;
    const tob::GameData& game = self.game;
    const std::filesystem::path& dataDir = self.dataDir;
    const double before = self.yougaDps;
    nlohmann::json shared = readJson(dataDir / "builds" / "youga_ultimate_one.json");
    HeroEditor memoryHero(game.traits, data.crafting);
    TalentEditor talents(game.boards, data.prisms);
    SlateEditor slates(data.slates);
    PactEditor pacts(data.pactspirits, data.fates);
    FollowerEditor follower(data.followers, game.skills);
    SkillsEditor skills(game.skills, game.traits);
    GearEditor gearTab(data);
    auto dps = [&] { return mainSkillDps(game, shared); };
    const std::pair<const char*, std::function<void()>> steps[] = {
        {"Hero", [&] { memoryHero.setBuild(&shared); }},       {"Talents", [&] { talents.setBuild(&shared); }},
        {"Slates", [&] { slates.setBuild(&shared); }},   {"Pactspirits", [&] { pacts.setBuild(&shared); }},
        {"Follower", [&] { follower.setBuild(&shared); }}, {"Skills", [&] { skills.setBuild(&shared); }},
        {"Gear", [&] { gearTab.setBuild(&shared); }}};
    for (const auto& [tab, load] : steps) {
        load();
        const double now = dps();
        if (std::abs(now - before) > before * 1e-9) std::cout << "    DPS after the " << tab << " tab loads: " << now << "\n";
    }
    check(std::abs(dps() - before) <= before * 1e-9, "same DPS once every tab has loaded the build");
}

// Loading a build through the tabs (as the window's applyBuild does) tidies older files; loading the tidied
// build again must leave it as it is, or Undo back to the opened build shows "unsaved changes" (bug review,
// 2026-11-03).
void checkLoadingTwice(const Selftest& self) {
    const CraftData& data = self.data;
    const tob::GameData& game = self.game;
    const std::filesystem::path& dataDir = self.dataDir;
    std::cout << "loading twice\n";
    HeroEditor heroTab(game.traits, data.crafting);
    TalentEditor talents(game.boards, data.prisms);
    SlateEditor slateTabs(data.slates);
    PactEditor pacts(data.pactspirits, data.fates);
    FollowerEditor followers(data.followers, game.skills);
    SkillsEditor skillTabs(game.skills, game.traits);
    GearEditor gearTabs(data);
    UpgradesPage upgrades(game, data, {});
    auto load = [&](nlohmann::json& b, bool keepView) {
        heroTab.setBuild(&b);
        talents.setBuild(&b);
        slateTabs.setBuild(&b, keepView);
        pacts.setBuild(&b);
        followers.setBuild(&b, keepView);
        skillTabs.setBuild(&b, keepView);
        gearTabs.setBuild(&b, keepView);
        if (SkillsEditor::applyGrantedMain(b, game.skills)) skillTabs.setBuild(&b, keepView);
        upgrades.setBuild(&b);
    };
    for (const auto& entry : std::filesystem::directory_iterator(dataDir / "builds")) {
        if (entry.path().extension() != ".json") continue;
        nlohmann::json once = readJson(entry.path());
        load(once, false);
        nlohmann::json twice = once;
        load(twice, true);
        if (once != twice) std::cout << "  changed by the second load: " << nlohmann::json::diff(once, twice).dump().substr(0, 600) << "\n";
        check(once == twice, entry.path().filename().string() + " is unchanged by loading it again");
    }
    // An older file: slates saved before kinds, a Z shape and a turned Space Rift.
    nlohmann::json older = readJson(dataDir / "builds" / "youga_ultimate_one.json");
    for (auto& s : older["slates"]) s.erase("kind");
    older["slates"].push_back({{"name", "Old slate (Z, Lv86)"}, {"lines", {"+10% Spell Damage"}}});
    older["slates"].push_back({{"name", "Old rift"}, {"shape", "Space Rift"}, {"rotation", 1}, {"lines", nlohmann::json::array()}});
    load(older, false);
    nlohmann::json olderAgain = older;
    load(olderAgain, true);
    check(older == olderAgain && older["slates"][older["slates"].size() - 2].value("shape", "") == "S",
          "an older build file is tidied once and unchanged by loading it again");
}

// The table as a season that renamed everything would have it: the same ids under other names.
nameids::Table renamedAll(const nameids::Table& table) {
    nameids::Table out;
    for (const auto& [kind, names] : table)
        for (const auto& [name, id] : names) out[kind][name + " (renamed)"] = id;
    return out;
}

nlohmann::json asJson(const nameids::Table& table) {
    nlohmann::json out = nlohmann::json::object();
    for (const auto& [kind, names] : table)
        for (const auto& [name, id] : names) out[kind][name] = id;
    return out;
}

// data/json/known_names.json: every name a build saved without ids may hold. It only grows: after new game data,
// TOB_KNOWN_NAMES=1 adds the names now (the ones a season dropped stay, with their ids).
void checkKnownNames(const nameids::Table& now, const std::filesystem::path& path) {
    nlohmann::json known = std::filesystem::exists(path) ? readJson(path) : nlohmann::json();
    if (!known.is_object()) known = nlohmann::json::object();
    if (qEnvironmentVariableIsSet("TOB_KNOWN_NAMES")) {
        known.merge_patch(asJson(now));
        std::ofstream(path, std::ios::binary) << known.dump(1) << '\n';
    }
    int missing = 0;
    for (const auto& [kind, names] : now)
        for (const auto& [name, id] : names)
            if (!known.contains(kind) || known[kind].value(name, 0LL) != id) ++missing;
    if (missing) std::printf("    known_names.json lacks %d names: run this area once with TOB_KNOWN_NAMES=1 and commit the file\n", missing);
    check(missing == 0, "known_names.json has every name of the data with its id");
}

// Names a season changed (NameIds.h): each saved build, with every name it uses renamed, comes back as it was.
void checkRenamed(const Selftest& self) {
    const auto start = std::chrono::steady_clock::now();
    const nameids::Table table = shareids::IdIndex(self.game, self.json).nameTable();
    const nameids::Names now(table), later(renamedAll(table));
    std::printf("    names and ids read in %.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    for (const char* kind : {"skills", "trees", "traits", "boards", "cores", "pactspirits", "fates", "legendaries", "bases"})
        check(table.contains(kind) && table.at(kind).size() > 20, std::string("names with ids: ") + kind);
    checkKnownNames(table, self.json / "known_names.json");

    int builds = 0, wrong = 0, untouched = 0;
    for (const auto& f : std::filesystem::directory_iterator(self.dataDir / "builds")) {
        if (f.path().extension() != ".json") continue;
        nlohmann::json original = readJson(f.path());
        now.update(original);   // a saved build may carry its ids already
        nlohmann::json build = now.withIds(original);
        const bool renamed = !later.update(build).empty() && !build.contains("name_ids");
        if (!renamed || build["skills"].value("main", "") == original["skills"].value("main", "") && !original["skills"].value("main", "").empty()) ++untouched;
        // Saved by the version that knows the later names, then opened by one that knows today's; and with no ids at all.
        nlohmann::json back = later.withIds(build), bare = build;
        now.update(back);
        nameids::Names(table, asJson(renamedAll(table))).update(bare);
        ++builds;
        if (back != original || bare != original) {
            ++wrong;
            std::printf("    %s: %s\n", f.path().filename().string().c_str(), nlohmann::json::diff(original, back != original ? back : bare).dump().substr(0, 400).c_str());
        }
    }
    check(builds > 0 && wrong == 0 && untouched == 0, "every build with all its names changed gets them back, by its own ids and by the known names");

    // A name with an id this data lacks (a newer version's) keeps its id; a name still in use is never changed.
    nlohmann::json newer = {{"skills", {{"main", "Tomorrow's Skill"}, {"active", {{{"name", "Frost Spike"}}}}}},
                            {"name_ids", {{"skills", {{"Tomorrow's Skill", 999999999}, {"Frost Spike", 7614}}}, {"other", 5}}}};
    const nlohmann::json skills = newer["skills"];
    check(now.update(newer).empty() && newer["skills"] == skills && newer["name_ids"] == nlohmann::json{{"skills", {{"Tomorrow's Skill", 999999999}}}} &&
              now.withIds(newer)["name_ids"]["skills"] == nlohmann::json{{"Tomorrow's Skill", 999999999}, {"Frost Spike", 7054}},
          "a newer version's name keeps its id, and a name still in use stays");
    // Another tool may write ids as text; an older app moves the table into a loadout.
    nlohmann::json other = nlohmann::json::parse(R"({"skills": {"main": "Old Spike"}, "loadouts": {"active": 0, "list": [{"name": "A"},
        {"name": "B", "parts": {"skills": {"main": "Old Spike"}, "name_ids": {"skills": {"Old Spike": "7054"}}}}]}})");
    now.update(other);
    check(other["skills"]["main"] == "Frost Spike" && other["loadouts"]["list"][1]["parts"] == nlohmann::json{{"skills", {{"main", "Frost Spike"}}}},
          "ids as text, and in a loadout's parts, are read");
}

QByteArray bytesOf(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return QByteArray::fromStdString({std::istreambuf_iterator<char>(in), {}});
}

// A saved build says the season of the data it was saved with; the open build never does.
void checkSeason(const Selftest& self) {
    const std::string season = seasondata::newestIn(bytesOf(self.json / "skills.json"));
    check(season.size() > 2 && season.starts_with("SS") && season.find_first_not_of("0123456789", 2) == std::string::npos, "the data's season: " + season);
    check(seasondata::newestIn(R"({"A": {"season": "SS9Season"}, "B": {"season": "SS15Season"}, "C": {"season": ""}})") == "SS15" && seasondata::newestIn("{}").empty(),
          "the newest season of the cards");
    const nlohmann::json build = nlohmann::json::parse(R"({"character_level": 90, "loadouts": {"active": 0, "list": [{"name": "A"}, {"name": "B", "parts": {"config": {}}}]}})");
    const nameids::Names now({}, {}, "SS15");
    nlohmann::json saved = now.withIds(build), older = saved;
    check(saved.value("season", "") == "SS15", "a saved build has its season");
    older["season"] = "SS14";
    older["loadouts"]["list"][1]["parts"]["season"] = "SS14";   // where an older app's loadout switch leaves it
    now.update(older);
    check(older == build && now.withIds(older) == saved, "opening takes the season out, saving writes the data's");
    nlohmann::json changed = saved;
    changed["character_level"] = 91;
    check(nameids::sameButSeason(build, saved) && !nameids::sameButSeason(build, changed), "a snapshot with no season is not a changed build");
}

} // namespace

// As Qt leaves it on a Linux computer set to a language with decimal commas (a player's report, 2027-01-01: a line's 1.1%
// and 1.4% gave the same DPS).
static void checkDecimalPoints(const Selftest& self) {
    const nlohmann::json build = readJson(self.dataDir / "builds" / "Mia_Sage_2.json");
    const double right = tob::buildDps(self.game, build);
    if (!std::setlocale(LC_ALL, "de-DE") && !std::setlocale(LC_ALL, "de_DE.UTF-8")) {
        std::printf("    no language with decimal commas here: not checked\n");
        return;
    }
    const bool comma = std::stod("1.4") == 1.0;
    prefs::readDecimalPoints();
    const bool point = std::stod("1.4") == 1.4;
    const double read = tob::buildDps(self.game, build);
    std::setlocale(LC_ALL, "C");
    check(comma && point && read == right, "numbers are read with a decimal point in a language that writes a comma");
}

void selftestBuilds(const Selftest& self) {
    checkDecimalPoints(self);
    checkRenamed(self);
    checkSeason(self);
    checkShareCodes(self);
    checkEveryTab(self);
    checkLoadingTwice(self);
    checkLoadoutBar(self.game, self.data, readJson(self.dataDir / "builds" / "Mia_Sage_2.json"));
}
