// The Crafter self-check, area "gear" (craft_selftest.h).
// Gear: the Crafter's lines, the inventory, item cards and tooltips.
#include "craft_selftest.h"

#include "CraftBoard.h"
#include "Effects.h"
#include "FollowerEditor.h"
#include "GameImages.h"
#include "CraftUndo.h"
#include "HeroEditor.h"
#include "NewItemWizard.h"
#include "PactEditor.h"
#include "PricelessLook.h"
#include "SlateEditor.h"
#include "Theme.h"

#include "tob/Upgrades.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>

#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QImage>
#include <QListWidget>
#include <QMimeData>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QTabBar>
#include <QThread>

#include <cmath>
#include <cstdio>
#include <iostream>
#include <set>

namespace {

// An imported item keeps the affix tiers its own item level allows (owner, 2026-11-25): rings at Lv. 88 and 90 are 86+
// items, with T1 affixes; they came in as 82 and lost them to T2. Below 86 there is no T1.
void checkItemLevelBrackets(const CraftData& data) {
    auto lines = [&](int level) {
        const nlohmann::json ring = {{"kind", "crafted"}, {"type", "Ring"}, {"base", "Eternal Gloom Darkness Ring"}, {"ilvl", level},
                                     {"corrosion", "none"}, {"base_affixes", nlohmann::json::array()}, {"suffixes", nlohmann::json::array()},
                                     {"prefixes", {{{"family", 1402103}, {"tier", "1"}, {"upgrade", 0}, {"values", {71.0}}}}}};
        CraftDialog dialog(data, "Ring 1", {{"slot", "Ring 1"}, {"name", "x"}, {"lines", nlohmann::json::array()}, {"craft", ring}});
        return dialog.item();
    };
    bool kept = true;
    for (const int level : {86, 88, 90, 99, 100, 105}) kept = kept && hasLine(lines(level), "+71% damage");
    check(kept && !hasLine(lines(85), "+71% damage"), "an imported item keeps the T1 affixes its item level allows (86 to 99, and Priceless)");
}

// The game's affix tiers tlidb lacks (affix_tiers.json): a Scepter's Intelligence T8-T12 and Max Mana T7-T12, offered on
// a low-level item and saved with their rolls.
void checkAffixTiers(const CraftData& data) {
    const nlohmann::json& rows = data.gearTypes["Scepter"]["prefixes"];
    auto row = [&](long long family, const char* tier) {
        const auto it = std::find_if(rows.begin(), rows.end(), [&](const nlohmann::json& r) {
            return r.value("family", 0LL) == family && r.value("tier", "") == tier;
        });
        return it == rows.end() ? std::string() : it->value("text", "");
    };
    check(row(1093400, "12") == "+(5–8) Intelligence" && row(1043400, "7") == "+(28–36) Max Mana",
          "the Scepter has the game's Intelligence T12 and Max Mana T7, which tlidb lacks");
    const nlohmann::json scepter = {{"kind", "crafted"}, {"type", "Scepter"}, {"base", "Withering Scepter"}, {"ilvl", 10},
                                    {"corrosion", "none"}, {"base_affixes", nlohmann::json::array()}, {"suffixes", nlohmann::json::array()},
                                    {"prefixes", {{{"family", 1093400}, {"tier", "12"}, {"upgrade", 0}, {"values", {6.0}}}}}};
    CraftDialog dialog(data, "Main Hand", {{"slot", "Main Hand"}, {"name", "x"}, {"lines", nlohmann::json::array()}, {"craft", scepter}});
    const nlohmann::json item = dialog.item();
    check(hasLine(item, "+6 Intelligence") && item["craft"]["prefixes"].size() == 1 &&
              item["craft"]["prefixes"][0].value("tier", "") == "12",
          "a Lv. 10 Scepter keeps a T12 Intelligence (+6) and saves its tier");
    // The crafting board stops at T7, as the game's does: its Intelligence range starts at T7's 15, not T12's 5.
    const auto board = dialog.possibleAffixes(0);
    check(std::any_of(board.begin(), board.end(), [](const CraftDialog::Possible& p) {
              return p.text.startsWith("+(15-") && p.text.endsWith(") Intelligence");
          }),
          "the crafting board leaves affix_tiers.json's tiers past T7 out of its ranges");
}

// Two wands of the same name tell themselves apart, and one item is never worn in both hands.
void checkSameNamedItems(const CraftData& data, const nlohmann::json& myth) {
    {
        nlohmann::json twins = myth;
        GearEditor twinTab(data);
        twinTab.setBuild(&twins);
        long long mainId = 0;
        for (const auto& [slot, id] : twins["equipped"].items())
            if (slot == "Main Hand") mainId = id.get<long long>();
        nlohmann::json copy;
        for (const auto& it : twins["inventory"])
            if (it.value("id", 0LL) == mainId) copy = it;
        copy["id"] = 900;
        copy.erase("craft");
        copy["lines"].back() = "+31% Minion Cast Speed";   // differs only in its last line
        twins["inventory"].push_back(copy);
        twins["equipped"]["Off Hand"] = mainId;            // a build file wearing one wand in both hands
        twinTab.setBuild(&twins);
        int wornTimes = 0;
        for (const auto& [slot, id] : twins["equipped"].items()) wornTimes += id.get<long long>() == mainId;
        const QStringList off = twinTab.slotChoices("Off Hand"), inv = twinTab.inventoryLabels();
        std::printf("    Off Hand choices: %s\n    inventory: %s\n", qPrintable(off.join(" / ")), qPrintable(inv.join(" / ")));
        // Myth owns two of these wands already (#1 main hand, #2 off hand); the copy is #3.
        const bool numbered = inv.join("\n").contains("Headless Cleric Wand #1 (") && inv.join("\n").contains("Headless Cleric Wand #2 (") &&
                              inv.join("\n").contains("Headless Cleric Wand #3 (+31% Minion Cast Speed)");
        const bool mainOffered = std::any_of(off.begin(), off.end(), [](const QString& c) { return c.startsWith("Headless Cleric Wand #1"); });
        check(wornTimes == 1 && numbered && !mainOffered && off.join("\n").contains("Headless Cleric Wand #3"),
              "same-named items are numbered with a line of their own, and an item is worn in one slot only");
    }
}

// Batch delete in the Gear tab's inventory (owner, 2026-11-22): a plain click selects, Ctrl-click adds (with the item
// already selected), Shift-click adds a run; worn items are never picked; one Delete is one change.
void checkGearBatchDelete(const CraftData& data, nlohmann::json mia) {
    GearEditor tab(data);
    tab.setBuild(&mia);
    int changes = 0;
    QObject::connect(&tab, &GearEditor::changed, [&changes] { ++changes; });
    std::vector<long long> bag, worn;   // the grid's order is the inventory's, worn items left out
    for (const auto& it : mia["inventory"]) {
        const long long id = it.value("id", 0LL);
        bool isWorn = false;
        for (const auto& [slot, wornId] : mia["equipped"].items()) isWorn = isWorn || wornId.get<long long>() == id;
        (isWorn ? worn : bag).push_back(id);
    }
    InventoryPicker* picker = tab.pickerForTest();
    if (bag.size() < 6 || worn.empty()) {
        check(false, "Mia_Sage_2 has 6 items in its inventory and some worn (batch delete fixture)");
        return;
    }
    tab.clickTileForTest(bag[0], Qt::NoModifier);
    check(picker->picked().empty(), "a plain click in the inventory picks nothing");
    tab.clickTileForTest(bag[2], Qt::ControlModifier);
    check(picker->picked() == std::vector<long long>{bag[0], bag[2]}, "Ctrl-click picks an item along with the selected one");
    tab.clickTileForTest(bag[5], Qt::ShiftModifier);
    check(picker->picked() == std::vector<long long>{bag[0], bag[2], bag[3], bag[4], bag[5]},
          "Shift-click picks the run from the last Ctrl-clicked item");
    tab.clickTileForTest(bag[3], Qt::ControlModifier);
    tab.clickTileForTest(worn[0], Qt::ControlModifier);
    check(picker->picked() == std::vector<long long>{bag[0], bag[2], bag[4], bag[5]},
          "Ctrl-click unpicks a picked item; worn items cannot be picked");
    if (const char* shot = env("TOB_BATCH_GEAR_SHOT")) {
        tab.resize(1280, 820);
        tab.show();
        QApplication::processEvents();
        tab.grab().save(shot);
        tab.hide();
    }
    const nlohmann::json equipped = mia["equipped"], items = mia["items"];
    const std::size_t before = mia["inventory"].size();
    check(tab.deletePicked(false) == 4 && changes == 1 && mia["inventory"].size() == before - 4 && picker->picked().empty(),
          "Delete takes the 4 picked items out of the inventory in one change");
    bool gone = true;
    for (const auto& it : mia["inventory"])
        for (long long id : {bag[0], bag[2], bag[4], bag[5]}) gone = gone && it.value("id", 0LL) != id;
    check(gone && mia["equipped"] == equipped && mia["items"] == items && tab.inventoryShown() == static_cast<int>(bag.size()) - 4,
          "batch delete leaves the worn items, their slots and the engine's items as they were");

    // Select mode: a plain click ticks; Select all ticks what the search shows; Clear unticks.
    picker->setSelectMode(true);
    tab.clickTileForTest(bag[1], Qt::NoModifier);
    check(picker->picked() == std::vector<long long>{bag[1]}, "in select mode a plain click picks");
    picker->selectAll();
    check(static_cast<int>(picker->picked().size()) == tab.inventoryShown(), "Select all picks every item the inventory shows");
    tab.searchInventory("no item is called this");
    check(picker->picked().empty() && tab.deletePicked(false) == 0 && changes == 1,
          "items the search hides are unpicked, so Delete never removes an item not shown");
    tab.searchInventory({});
    picker->selectAll();
    picker->clear();
    check(picker->picked().empty(), "Clear unpicks every item");
}

// The row of a card that starts with a text, or -1.
int at(const ItemCard& card, const QString& start) {
    for (std::size_t i = 0; i < card.rows.size(); ++i)
        if (card.rows[i].text.startsWith(start)) return static_cast<int>(i);
    return -1;
};

// The Youga reference build's editor-made parts (crafted items, Pactspirits with Fates) are exactly what the
// editors make of their saved choices.
void checkYougaParts(const Selftest& self) {
    const CraftData& data = self.data;
    const std::filesystem::path& json = self.json;
    const std::filesystem::path& dataDir = self.dataDir;
    const nlohmann::json youga = readJson(dataDir / "builds" / "youga_ultimate_one.json");
    nlohmann::json again = youga;
    bool same = true;
    for (auto& it : again["items"])
        if (it.contains("craft")) {
            CraftDialog dialog(data, QString::fromStdString(it.value("slot", "")), it);
            if (dialog.item()["lines"] != it["lines"]) {
                same = false;
                std::printf("    %s differs\n", it.value("slot", "").c_str());
            }
        }
    PactEditor::writeLines(again, data.pactspirits, data.fates);
    FollowerEditor::writeLines(again, data.followers, readJson(json / "skills.json"));
    check(same && again["pactspirits"] == youga["pactspirits"] && again["follower"] == youga["follower"],
          "the Youga build's crafted parts match their editors");
    // Its slate board as the slate editor has it: legal, and loading it changes no slate.
    nlohmann::json board = youga;
    SlateEditor slateTab(data.slates);
    slateTab.setBuild(&board);
    const QStringList slateIssues = SlateEditor::problems(board);
    for (const QString& p : slateIssues) std::printf("    %s\n", qPrintable(p));
    check(slateIssues.isEmpty() && board["slates"] == youga["slates"], "the Youga slate board is legal and unchanged by the editor");
    {   // Settings > Slate animations: on, the board moves between frames; off, it is one still frame
        const bool was = effects::state().slate;   // set here only, not saved: the owner's settings stay as they are
        slateTab.resize(1400, 900);
        auto twoFrames = [&slateTab] {
            const QImage a = slateTab.grab().toImage();
            QThread::msleep(250);
            return a == slateTab.grab().toImage();
        };
        effects::state().slate = true;
        const bool stillOn = twoFrames();
        if (const char* shot = env("TOB_TALENT_SHOT")) slateTab.grab().save(QString(shot).replace(".png", "_slates.png"));
        effects::state().slate = false;
        const bool stillOff = twoFrames();
        effects::state().slate = was;
        check(!stillOn && stillOff, "the slate board animates with Slate animations on and is a still frame with it off");
    }
    // Fallen Starlight (Myth, 2026-11-03): 4 mods, at most 2 of them Legendary Medium or Medium; Micro anywhere.
    {
        nlohmann::json starlit = youga;
        nlohmann::json* fallen = nullptr;
        for (auto& s : starlit["slates"])
            if (s.value("name", "").rfind("Fallen Starlight", 0) == 0) fallen = &s;
        auto starlightIssues = [&starlit] {
            QStringList out;
            for (const QString& p : SlateEditor::problems(starlit))
                if (p.contains("Fallen Starlight")) out << p;
            return out;
        };
        QStringList tooMany, allMicro;
        if (fallen) {
            nlohmann::json& mods = (*fallen)["mods"];
            const nlohmann::json kept = mods;
            mods.push_back({{"text", "+10% Spell Damage"}, {"kind", "medium"}});
            tooMany = starlightIssues();
            mods = kept;
            for (auto& m : mods)
                if (m.value("kind", "") == "medium") m["kind"] = "micro";
            allMicro = starlightIssues();
        }
        check(fallen && tooMany.size() == 2 && allMicro.isEmpty(),
              "Fallen Starlight holds 4 mods, at most 2 Legendary Medium or Medium, the rest Micro");
    }
    if (const char* shot = env("TOB_YOUGA_SLATES")) {
        slateTab.resize(1400, 900);
        slateTab.show();
        for (int k = 0; k < 3; ++k) QApplication::processEvents();
        slateTab.grab().save(shot);
    }
    // Editing a legendary shows only its own lines (Malign Embrace: 4 rolled lines, so 4 Corroded boxes), one at a
    // time on its board.
    for (const auto& it : youga["items"])
        if (it.value("slot", "") == "Helmet") {
            CraftDialog dialog(data, "Helmet", it);
            dialog.show();
            QApplication::processEvents();
            int boxes = 0, shown = 0;
            for (QCheckBox* b : dialog.findChildren<QCheckBox*>()) {
                boxes += b->text() == "Corroded";
                shown += b->text() == "Corroded" && b->isVisible();
            }
            std::printf("    Corroded boxes: %d, shown %d\n", boxes, shown);
            check(boxes == 4 && shown == 1, "editing Malign Embrace shows only its own lines");
        }
}

// The Myth friend's Youga, mapped to editor choices: its items rebuild to the same lines and its board is legal.
void checkMythAndMiaParts(const Selftest& self) {
    const CraftData& data = self.data;
    const std::filesystem::path& dataDir = self.dataDir;
    const nlohmann::json myth = readJson(dataDir / "builds" / "youga_myth_test.json");
    bool same = true;
    for (const auto& it : myth["items"]) {
        if (!it.contains("craft")) {
            same = false;
            std::printf("    %s has no craft\n", it.value("slot", "").c_str());
            continue;
        }
        CraftDialog dialog(data, QString::fromStdString(it.value("slot", "")), it);
        if (dialog.item()["lines"] != it["lines"]) {
            same = false;
            std::printf("    %s differs\n", it.value("slot", "").c_str());
        }
    }
    check(same, "the Myth build's items are all crafted and match the Crafter");
    // Mia's too, her First Aember gloves included.
    const nlohmann::json mia = readJson(dataDir / "builds" / "Mia_Sage.json");
    bool miaSame = true;
    for (const auto& it : mia["items"]) {
        if (!it.contains("craft")) continue;
        CraftDialog dialog(data, QString::fromStdString(it.value("slot", "")), it);
        if (dialog.item()["lines"] != it["lines"]) {
            miaSame = false;
            std::printf("    Mia %s differs\n", it.value("slot", "").c_str());
        }
    }
    check(miaSame, "Mia's crafted items, her First Aember gloves included, match the Crafter");
    // Dev: TOB_CRAFT_SHOT=<png> saves the Crafter with her gloves.
    if (const char* shot = env("TOB_CRAFT_SHOT"))
        for (const auto& it : mia["items"])
            if (it.value("slot", "") == "Gloves") {
                CraftDialog dialog(data, "Gloves", it);
                dialog.resize(760, 980);
                dialog.show();
                for (int k = 0; k < 3; ++k) QApplication::processEvents();
                dialog.grab().save(shot);
            }
    nlohmann::json board = myth;
    SlateEditor slateTab(data.slates);
    slateTab.setBuild(&board);
    const QStringList slateIssues = SlateEditor::problems(board);
    for (const QString& p : slateIssues) std::printf("    %s\n", qPrintable(p));
    check(slateIssues.isEmpty() && board["slates"] == myth["slates"], "the Myth slate board is legal and unchanged by the editor");
}

// Crafter blocks worked out to their lines: a crafted helmet, a Vorax limb, a legendary, and gloves made from First Aember.
void checkCraftedItems(const Selftest& self) {
    const CraftData& data = self.data;
    // Crafted helmet: Max Life prefix at T1 with a chosen roll, upgraded once by Arrogance (T1 -> T0).
    const auto& helmet = data.gearTypes["STR Helmet"];
    long long lifeFamily = 0;
    for (const auto& r : helmet["prefixes"])
        if (r["text"].get<std::string>().find("Max Life") != std::string::npos && r["library"] == "Basic") {
            lifeFamily = r["family"].get<long long>();
            break;
        }
    nlohmann::json crafted = {{"kind", "crafted"}, {"type", "STR Helmet"}, {"base", "Ranger's Broken Mask"}, {"ilvl", 100},
                              {"corrosion", "arrogance"},
                              {"base_affixes", nlohmann::json::array()},
                              {"prefixes", {{{"family", lifeFamily}, {"tier", "1"}, {"upgrade", 1}, {"values", {250}}}}},
                              {"suffixes", nlohmann::json::array()}};
    nlohmann::json item = craft(data, "Helmet", crafted);
    check(hasLine(item, "+1920 Gear Armor"), "base implicit line kept");
    check(hasLine(item, "+250 Max Life"), "Arrogance-upgraded Max Life (T0 range) with the chosen roll");
    check(item["craft"]["prefixes"][0]["upgrade"] == 1, "upgrade saved");

    // Vorax chest with a Ghost Slaughter organ line corroded by Hyperplastic.
    nlohmann::json vorax = {{"kind", "vorax"}, {"type", "Vorax Limb: Chest"}, {"ilvl", 100}, {"corrosion", "hyperplastic"},
                            {"organ", {{"legendary", "Ghost Slaughter"},
                                       {"lines", {{{"text", "Loses Fervor at Low Life"}, {"corroded", true}, {"values", nlohmann::json::array()}}}}}}};
    item = craft(data, "Chest", vorax);
    check(hasLine(item, "Consumes all Fervor Rating when at Low Life. Restores 0.5% Life for every Fervor Rating consumed. Interval: 4s."),
          "corroded organ line uses its counterpart");

    // Ghost Slaughter with Desecration: two lines corroded, implicit kept.
    nlohmann::json legendary = {{"kind", "legendary"}, {"corrosion", "desecration"},
                                {"legendary", {{"name", "Ghost Slaughter"},
                                               {"lines", {{{"corroded", true}, {"values", {400}}},
                                                          {{"corroded", true}, {"values", {40}}},
                                                          {{"corroded", false}, {"values", nlohmann::json::array()}},
                                                          {{"corroded", false}, {"values", {11}}},
                                                          {{"corroded", false}, {"values", nlohmann::json::array()}}}}}}};
    item = craft(data, "Gloves", legendary);
    check(hasLine(item, "+1777 Gear Armor"), "legendary implicit kept");
    check(hasLine(item, "+400 Max Life"), "corroded Max Life with roll");
    check(hasLine(item, "+40% Skill Area"), "corroded line's added stat is its own line");
    check(hasLine(item, "Consumes 11% of current Life and Energy Shield per second while Fervor is active"), "uncorroded roll");

    // Made from First Aember (Mia's Israfel's Laws): two Aember Bases, three lines upgraded, and no implicit (owner:
    // lost only when a Mutation added Aember Bases).
    auto israfel = [](const nlohmann::json& aember) {
        return nlohmann::json{{"kind", "legendary"}, {"corrosion", "aember"},
                              {"legendary", {{"name", "Israfel's Laws"}, {"aember", aember},
                                             {"lines", {{{"corroded", true}, {"values", {492}}},
                                                        {{"corroded", false}, {"values", {20}}},
                                                        {{"corroded", true}, {"values", {18}}},
                                                        {{"corroded", true}, {"values", nlohmann::json::array()}}}}}}};
    };
    item = craft(data, "Gloves", israfel({{{"text", "+(15–20)% chance to Mark the target on hit"}, {"values", {20}}},
                                          {{"text", "+1 to Max Tenacity Blessing Stacks"}, {"values", nlohmann::json::array()}}}));
    std::vector<std::string> mia = {"+492 gear Energy Shield", "+20% Blessing Duration",
                                    "+18% additional Cold Damage for every stack of Focus Blessing",
                                    "+4% Critical Strike Damage per stack of Focus Blessing owned",
                                    "+20% chance to Mark the target on hit", "+1 to Max Tenacity Blessing Stacks"};
    check(item["lines"] == nlohmann::json(mia) && item["craft"].value("corrosion", "") == "aember" &&
              item["craft"]["legendary"]["aember"].size() == 2,
          "First Aember: Mia's gloves, two Aember Bases and three upgraded lines, no implicit");
    item = craft(data, "Gloves", israfel(nlohmann::json::array()));
    check(hasLine(item, "+120 gear Energy Shield"), "First Aember without Aember Bases keeps the implicit");
    nlohmann::json grasp = israfel(nlohmann::json::array());
    grasp["legendary"] = {{"name", "Grasp of Truth"}, {"lines", nlohmann::json::array()}};
    item = craft(data, "Gloves", grasp);
    check(item["craft"].value("corrosion", "") == "none", "only a Matchless Legendary Glove can be made from First Aember");
}

// An old build file moves its items into the inventory, still worn, with the same DPS.
void checkInventoryMigration(const Selftest& self) {
    const CraftData& data = self.data;
    const tob::GameData& game = self.game;
    const std::filesystem::path& dataDir = self.dataDir;
    nlohmann::json build = readJson(dataDir / "builds" / "youga_ultimate_one.json");
    const double before = mainSkillDps(game, build);
    GearEditor gear(data);
    gear.setBuild(&build);
    const double after = mainSkillDps(game, build);
    std::cout << "Youga DPS before " << before << ", after inventory migration " << after << "\n";
    check(build["inventory"].size() == build["items"].size(), "every item is in the inventory and worn");

    // An older build's "Custom" gear item becomes Extra modifiers; the DPS is the same.
    nlohmann::json custom = build;
    custom["inventory"].push_back({{"id", 99}, {"slot", "Custom"}, {"name", "Custom modifiers"}, {"lines", {"+10% damage"}}});
    custom["equipped"]["Custom"] = 99;
    custom["items"].push_back({{"slot", "Custom"}, {"name", "Custom modifiers"}, {"lines", {"+10% damage"}}});
    const double withItem = mainSkillDps(game, custom);
    GearEditor moved(data);
    moved.setBuild(&custom);
    check(custom["extra_lines"] == nlohmann::json{"+10% damage"} && !custom["equipped"].contains("Custom") &&
              custom["inventory"].size() == build["inventory"].size(),
          "a Custom gear item moves to Extra modifiers");
    check(std::abs(mainSkillDps(game, custom) - withItem) <= withItem * 1e-9,
          "same DPS after moving Custom lines");
    check(std::abs(after - before) <= before * 1e-9, "same DPS after migration");
}

// A new item starts at its most Energy (a tester's request, 2026-12-23), and the Crafter keeps it.
void checkNewItemEnergy(const CraftData& data) {
    GearEditor gear(data);
    NewItemWizard wizard(data, [&](const nlohmann::json& item) { return gear.cardForItem(item); });
    const std::map<QString, int> small = {{"Helmet", 61}, {"Chest", 122}, {"Gloves", 61}, {"Boots", 61}, {"Shield", 61}};
    QStringList wrong;
    int oneHanded = 0, twoHanded = 0;
    const auto look = [&](const QString& slot, const QString& name) {
        wizard.chooseItem(name);
        const nlohmann::json item = CraftDialog(data, wizard.craftSlot(), gear.withFullEnergy(wizard.item())).item();
        const int energy = item.value("energy", 0);
        const auto known = small.find(slot);
        if (slot == "Weapon") {
            (energy == 122 ? twoHanded : oneHanded) += 1;
            if (energy != 122 && energy != 61) wrong << name;
        } else if (energy != (known == small.end() ? 0 : known->second)) {
            wrong << slot + " " + name + " " + QString::number(energy);
        }
    };
    for (const QString& slot : wizard.slotNames()) {
        wizard.chooseKind("Crafted Item");
        wizard.chooseSlot(slot);
        for (const QString& type : slot == "Weapon" ? wizard.typeNames() : QStringList{QString()}) {
            if (!type.isEmpty()) wizard.chooseType(type);
            look(slot, wizard.itemNames().value(0));
        }
    }
    wizard.chooseKind("Vorax Crafting");
    look("Chest", "Vorax Limb: Chest");
    look("Ring", "Vorax Aberrant Limb: Digits");
    wizard.chooseKind("Legendary");
    look("Helmet", "Malign Embrace");
    check(wrong.isEmpty() && oneHanded > 0 && twoHanded > 0,
          ("a new item has all its Energy: 61, 122 on chests and two-handed weapons, none on jewellery and belts " + wrong.join(", ")).toStdString());
}

// A click picks the item and closes New item with the mouse still on the tile: its card goes too.
void checkNewItemCardCloses(const CraftData& data) {
    GearEditor gear(data);
    NewItemWizard wizard(data, [&](const nlohmann::json& item) { return gear.cardForItem(item); });
    wizard.chooseKind("Crafted Item");
    wizard.chooseSlot("Chest");
    wizard.show();
    ItemTile* tile = nullptr;
    for (ItemTile* t : wizard.page()->findChildren<ItemTile*>())
        if (!tile && t->isVisible()) tile = t;
    auto* card = wizard.findChild<ItemCardPopup*>();
    if (tile) emit tile->hovered();
    const bool shown = card && card->isVisible();
    if (tile) emit tile->clicked();
    check(shown && !wizard.isVisible() && !card->isVisible() && !wizard.item().is_null(), "one click picks an item in New item, and its hover card closes with it");
}

// The Organ Grafts tab's sub-tabs: a gear slot each, opened on the limb's own; the search goes to a tab that has what it finds.
void checkGraftTabs(const CraftData& data) {
    const auto limb = [&](const char* slot, const char* type) {
        auto dialog = std::make_unique<CraftDialog>(data, slot, nlohmann::json{{"slot", slot}, {"craft", {{"kind", "vorax"}, {"type", type}, {"ilvl", 100}}}});
        dialog->selectSlot(0);
        dialog->setPickerTab(3);
        return dialog;
    };
    const auto chest = limb("Chest", "Vorax Limb: Chest");
    const QStringList own = chest->organNames();
    chest->showOrganTab(0);
    const QStringList gloves = chest->organNames();
    bool apart = !own.isEmpty() && !gloves.isEmpty();
    for (const QString& name : gloves) apart = apart && !own.contains(name);
    check(chest->organTabNames() == QStringList{"Gloves", "Chest Armor"} && apart && own.contains("Silent Avowal") != gloves.contains("Silent Avowal"),
          "a Vorax chest's grafts: a tab for Gloves and one for Chest, opened on Chest");
    chest->searchOrgans(own.front());
    check(chest->organNames().contains(own.front()), "the graft search opens the tab that has the legendary");
    chest->searchOrgans("");
    chest->chooseOrgan(gloves.front());
    check(chest->organNames() == gloves, "a chosen legendary's own tab is open");
    chest->chooseOrgan("Folklore of Locking Fingers");
    int fixed = 0;
    for (const auto& l : data.legendaries)
        if (l.value("name", "") == "Folklore of Locking Fingers") fixed = static_cast<int>(l["lines"].size());
    std::printf("    Folklore of Locking Fingers: %d fixed lines, %d to graft\n", fixed, int(chest->pickerLines().size()));
    check(fixed > 0 && chest->pickerLines().size() > fixed, "the lines a legendary rolls one of can be grafted");
    // A player's report (2026-12-31): a Vorax ring offered only Verdant Steps' fixed line, none of the ten it rolls.
    const auto digits = limb("Ring 1", "Vorax Limb: Digits");
    digits->chooseOrgan("Verdant Steps");
    const QStringList verdant = digits->pickerLines();
    digits->pickLine("Origin of Thunder gains an additional effect: +");
    const std::string thunder = digits->item()["lines"].dump();
    check(verdant.size() == 11 && thunder.find("+8% additional Lightning Damage for you and your Minions") != std::string::npos,
          "a Vorax ring grafts any of Verdant Steps' lines, the rolled ones too");
    const auto neck = limb("Amulet", "Vorax Limb: Neck");
    neck->chooseOrgan("Unholy Prayer");
    check(neck->pickerLines().size() == 6, "each of Unholy Prayer's two Blessing lines is a graft of its own");
    // No legendary's rolled lines are missing, nor offered twice; a corroded limb has a corroded version of each.
    int unread = 0;
    for (const auto& l : data.legendaries) {
        const nlohmann::json lines = graftableLines(l), permanent = l.value("lines", nlohmann::json::array());
        std::set<std::string> texts, always;
        for (const auto& line : permanent) always.insert(line.value("text", ""));   // Blight's have no corroded version
        for (const auto& line : lines) {
            texts.insert(line.value("text", ""));
            unread += !always.contains(line.value("text", "")) && line.value("corroded", "").empty();
        }
        unread += static_cast<int>(lines.size() - permanent.size()) - static_cast<int>(texts.size() - always.size());
        for (const auto& [group, options] : l["variants"].items())
            if (group.starts_with("<") && !group.ends_with(" Corroded") && !l.value("pair_ids", nlohmann::json::object()).contains(group))
                for (const auto& o : options) unread += !texts.contains(o.get<std::string>());
        if (l.value("name", "") == "Unholy Prayer") {
            const std::string all = lines.dump();
            check(all.find("+1 to Max Focus Blessing Stacks | +10% additional damage") != std::string::npos && all.find("Resistance") == std::string::npos,
                  "a corroded Unholy Prayer graft keeps its added damage with its Max Blessing line");
        }
        if (unread) { std::printf("    graft lines wrong: %s\n", l.value("name", "").c_str()); break; }
    }
    check(unread == 0, "every line a legendary can roll can be grafted, once, with its corroded version");
    check(limb("Helmet", "Vorax Limb: Head")->organTabNames() == QStringList{"Helmet", "Necklace"} &&
              limb("Ring 1", "Vorax Limb: Digits")->organTabNames() == QStringList{"Boots", "Belt", "Ring"},
          "a Vorax head grafts Helmets and Necklaces, a digit Boots, Belts and Rings");
}

// Gear tooltips: a worn item shows the DPS without it; a spare copy shows the change in each slot it fits.
void checkGearTooltips(const Selftest& self) {
    const CraftData& data = self.data;
    const tob::GameData& game = self.game;
    const nlohmann::json myth = readJson(self.dataDir / "builds" / "youga_myth_test.json");
    nlohmann::json gearBuild = myth;
    GearEditor gearTab(data);
    gearTab.setDpsFunction([&game](const nlohmann::json& b) { return tob::buildDps(game, b); });
    gearTab.setBuild(&gearBuild);
    long long ringId = 0;
    for (const auto& it : gearBuild["inventory"])
        if (it.value("slot", "") == "Ring 1") ringId = it.value("id", 0LL);
    const QString worn = gearTab.dpsTooltip(ringId);
    nlohmann::json spare;
    for (const auto& it : gearBuild["inventory"])
        if (it.value("id", 0LL) == ringId) spare = it;
    spare["id"] = 999;
    gearBuild["inventory"].push_back(spare);
    const QString swap = gearTab.dpsTooltip(999);
    const QString empty = gearTab.slotTooltip("Ring 2", 0);
    std::printf("    worn ring: %s\n    spare ring: %s\n    empty Ring 2: %s\n", qPrintable(worn), qPrintable(swap),
                qPrintable(empty));
    checkSameNamedItems(data, myth);
    check(worn.contains("Worn in Ring 1. Without it:") && worn.contains("-") && swap.contains("In Ring 1") &&
              swap.contains("In Ring 2") && swap.contains("+0.00%") && empty.contains("Empty</b> in Ring 2"),
          "gear tooltips show the DPS change of wearing or removing an item");
}

// A gear hover shows its card at once and its DPS when it is worked out, once for each build (2026-12-30: the card used to
// wait for it).
void checkHoverDoesNotWait(const Selftest& self) {
    nlohmann::json build = readJson(self.dataDir / "builds" / "Mia_Sage_2.json");
    auto open = std::make_shared<std::atomic<bool>>(false);
    auto calls = std::make_shared<std::atomic<int>>(0);
    GearEditor tab(self.data);
    // A DPS that is not ready until `open`: 100 with the build as it is, 50 without an item.
    const std::size_t worn = build["equipped"].size();
    tab.setDpsFunction([open, calls, worn](const nlohmann::json& b) {
        ++*calls;
        while (!*open) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return b["equipped"].size() < worn ? 50.0 : 100.0;
    });
    tab.setBuild(&build);
    ItemTile* tile = nullptr;
    for (ItemTile* t : tab.findChildren<ItemTile*>())
        if (!tile && t->id() > 0) tile = t;
    auto* popup = tab.findChild<ItemCardPopup*>();
    if (!tile || !popup) return check(false, "the Gear tab has a worn item and its card");
    auto note = [popup] {
        for (const QLabel* l : popup->findChildren<QLabel*>())
            if (l->text().contains("Without it:")) return l->text();
        return QString();
    };
    auto waitFor = [&](const char* text) {
        for (int i = 0; i < 500 && !note().contains(text); ++i) {
            QApplication::processEvents(QEventLoop::AllEvents, 10);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return note().contains(text);
    };
    emit tile->hovered();
    const bool atOnce = popup->isVisible() && note().contains(QString::fromUtf8("…"));
    *open = true;
    const bool filled = waitFor("-50.00%");
    const int asked = *calls;
    emit tile->left();
    emit tile->hovered();
    check(atOnce && filled && note().contains("-50.00%") && *calls == asked, "a gear hover shows its card at once, then its DPS, and keeps it");
    build["character_level"] = 1;   // another build: worked out again
    emit tile->left();
    emit tile->hovered();
    check(note().contains(QString::fromUtf8("…")) && waitFor("-50.00%") && *calls > asked, "a changed build's hover DPS is worked out again");
}

// The hover cards read an item through a crafting window that skips its boards: the same rows as the full window's.
void checkCardOnlyCrafter(const Selftest& self) {
    QStringList differ;
    int items = 0;
    for (const char* name : {"Mia_Sage_2.json", "Girth_Rosa.json", "Rehan2_BerserkingBlade_test.json", "Funkie_HammerOfAsh.json"}) {
        const nlohmann::json build = readJson(self.dataDir / "builds" / name);
        for (const auto& item : build.value("inventory", nlohmann::json::array())) {
            if (!item.contains("craft")) continue;
            QString kind = QString::fromStdString(item.value("slot", ""));
            if (kind.startsWith("Ring")) kind = "Ring";
            const CraftDialog full(self.data, kind, item), quick(self.data, kind, item, nullptr, true);
            const auto a = full.cardRows(), b = quick.cardRows();
            const bool same = full.gearTypeName() == quick.gearTypeName() && full.requiredLevel() == quick.requiredLevel() &&
                              std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const auto& x, const auto& y) {
                                  return x.text == y.text && x.kind == y.kind && x.tier == y.tier && x.corroded == y.corroded &&
                                         x.ranged == y.ranged && x.suffix == y.suffix;
                              });
            ++items;
            if (!same) differ << QString::fromStdString(item.value("name", ""));
        }
    }
    check(items > 10 && differ.isEmpty(), ("hover cards read items as the crafting window does " + differ.join(", ")).toStdString());
}

// The Details view (owner, 2026-10-31, from the game's): tier boxes, sections with their counts and limits,
// and each roll's range after its value. A Vorax limb's grafts head its Pre-fix section and count in it.
void checkItemDetails(const Selftest& self, GearEditor& cardTab, nlohmann::json& mia2) {
    const CraftData& data = self.data;
    const tob::GameData& game = self.game;
    const std::filesystem::path& dataDir = self.dataDir;
    const ItemCard chest = cardTab.cardFor(10), wand = cardTab.cardFor(12), laws = cardTab.cardFor(9),
                   notes = cardTab.cardFor(18);
    const auto row = [&](const ItemCard& card, const QString& start) -> const ItemCard::Row* {
        const int i = at(card, start);
        return i >= 0 ? &card.rows[i] : nullptr;
    };
    const ItemCard::Row* armorPen = row(wand, "+22% Armor DMG");
    const ItemCard::Row* graft = row(chest, "Silent Avowal:Absolve My Sin");
    const ItemCard::Row* block = row(chest, "+20% Block Ratio");
    const ItemCard::Row* baseAffix = row(wand, "+5% Armor DMG");
    std::printf("    details: %s | %s | %s\n", armorPen ? qPrintable(armorPen->detailText) : "-",
                graft ? qPrintable(graft->tierLabel) : "-", qPrintable(chest.headings.at(5)));
    check(armorPen && armorPen->detailText.contains(QRegularExpression("^\\+22\\(\\d+-\\d+\\)% Armor DMG")) &&
              armorPen->tierLabel.startsWith("T") && baseAffix && baseAffix->tierLabel.isEmpty() && graft &&
              graft->tierLabel == "T1" && block && block->tierLabel.isEmpty() &&
              at(chest, "Silent Avowal:Absolve My Sin") < at(chest, "+2 Active Skill Level") &&
              graft->section == chest.rows[at(chest, "+2 Active Skill Level")].section &&
              chest.headings.at(5) == "Pre-fix (3/3)" && chest.headings.at(6) == "Suffix (3/3)" &&
              notes.headings.at(4) == "Blending Affix (1/1)" && laws.headings.at(7) == "Legendary affix" &&
              chest.headings.at(2) == "Base Affix" &&
              row(laws, "+33% Blessing Duration")->tierLabel == "T0",
          "Details: tier boxes, section counts, roll ranges; Vorax grafts lead the Pre-fix section");
    // A graft sits in the slot it rolled on (owner, 2026-10-31): Wield My Sword moved to the second suffix.
    for (auto& it : mia2["inventory"])
        if (it.value("id", 0LL) == 10) {
            const nlohmann::json saved = it;
            it["craft"]["organ"]["lines"][1]["side"] = "suffix";
            it["craft"]["organ"]["lines"][1]["at"] = 1;
            const ItemCard moved = cardTab.cardFor(10);
            const int sword = at(moved, "Silent Avowal:Wield My Sword");
            check(sword > 0 && moved.rows[sword].section == 6 && moved.rows[sword - 1].section == 6 &&
                      moved.rows[sword + 1].section == 6 && moved.headings.at(5) == "Pre-fix (2/3)" &&
                      moved.headings.at(6) == "Suffix (4/3)",
                  "a Vorax graft sits in the affix slot it rolled on");
            CraftDialog reread(data, "Chest", it);
            check(reread.item()["craft"]["organ"]["lines"][1].value("side", "") == "suffix" &&
                      reread.item()["craft"]["organ"]["lines"][1].value("at", -1) == 1,
                  "the Crafter keeps a graft's slot");
            // The Organ Grafts tab (owner, 2026-10-31): the limb's graftable legendaries, searchable; a
            // chosen one's lines; once one line is grafted, other slots offer only that legendary's lines.
            CraftDialog fresh(data, "Chest", {{"slot", "Chest"}, {"craft", {{"kind", "vorax"}, {"type", "Vorax Limb: Chest"},
                                                                            {"ilvl", 100}}}});
            fresh.selectSlot(0);
            fresh.setPickerTab(3);
            const QStringList allOrgans = fresh.organNames();
            fresh.searchOrgans("silent");
            QCoreApplication::processEvents();
            const QStringList found = fresh.organNames();
            fresh.chooseOrgan("Silent Avowal");
            const QStringList organLines = fresh.pickerLines();
            if (!organLines.isEmpty()) fresh.pickLine(organLines.first().left(16));
            const QString grafted = fresh.slotText(0);
            fresh.selectSlot(1);
            fresh.setPickerTab(3);
            const QStringList lockedNames = fresh.organNames();
            const QStringList secondLines = fresh.pickerLines();
            if (organLines.size() > 1) fresh.pickLine(organLines.at(1).left(16));
            const auto organJson = fresh.item()["craft"].value("organ", nlohmann::json::object());
            std::printf("    organ grafts: %d legendaries, 'silent' %s | %s | lines %d/%d\n", int(allOrgans.size()),
                        qPrintable(found.join(", ")), qPrintable(grafted), int(organLines.size()),
                        int(secondLines.size()));
            check(allOrgans.size() > 3 && found.contains("Silent Avowal") && found.size() < allOrgans.size() &&
                      grafted.startsWith("Silent Avowal: ") && lockedNames.isEmpty() && secondLines == organLines &&
                      fresh.slotText(1).startsWith("Silent Avowal: ") && organJson.value("lines", nlohmann::json::array()).size() == 2 &&
                      organJson["lines"][1].value("at", -1) == 1,
                  "the Organ Grafts tab: legendaries, search, lines; one legendary per limb");
            it = saved;
        }
    // A Vorax graft is inactive while its legendary is worn (owner, 2026-11-01): Girth's Vorax ring (id 7)
    // with Dawn Break grafts, and Dawn Break worn as his other ring. The card greys them with "(Inactive)",
    // as the game's does; the Crafter saves each graft's lines ("resolved") for the engine.
    {
        nlohmann::json girth = readJson(dataDir / "builds" / "Girth_Rosa.json");
        GearEditor girthGear(data);
        girthGear.setBuild(&girth);
        auto grafted = [](const ItemCard& card) {
            QStringList out;
            for (const ItemCard::Row& r : card.rows)
                if (r.text.startsWith("Dawn Break:")) out << r.text;
            return out;
        };
        const QStringList before = grafted(girthGear.cardFor(7));
        girth["inventory"].push_back({{"id", 99},
                                      {"slot", "Ring 1"},
                                      {"name", "Dawn Break"},
                                      {"craft", {{"kind", "legendary"}, {"legendary", {{"name", "Dawn Break"}}}}},
                                      {"lines", {"+35 Max Life", "Have Fervor", "+1% additional damage per 2 Fervor Rating"}}});
        girthGear.wear("Ring 1", 99);
        const QStringList after = grafted(girthGear.cardFor(7));
        check(before.size() == 2 && !before.join("").contains("Inactive") && after.size() == 2 &&
                  after.filter("(Inactive)").size() == 2,
              "a Vorax graft's card row reads (Inactive) while its legendary is worn");
        nlohmann::json limb;
        for (const auto& it : girth["inventory"])
            if (it.value("id", 0LL) == 7) limb = it;
        const auto organ = CraftDialog(data, "Ring", limb).item()["craft"]["organ"]["lines"];
        check(organ.size() == 2 && organ[0].value("resolved", nlohmann::json::array()) == nlohmann::json{"Have Fervor"} &&
                  organ[1].value("resolved", nlohmann::json::array()) ==
                      nlohmann::json{"+1% additional damage per 2 Fervor Rating"},
              "the Crafter saves a graft's lines");
        // Only 1 Vorax Gear can be worn (tlidb's limb pages; alpha feedback 2026-11-01): wearing a Vorax
        // chest takes the Vorax ring off, and the menus' DPS preview says so.
        girth["inventory"].push_back({{"id", 98},
                                      {"slot", "Chest"},
                                      {"name", "Vorax Limb: Chest"},
                                      {"craft", {{"kind", "vorax"}, {"type", "Vorax Limb: Chest"}}},
                                      {"lines", {"+100 Max Life"}}});
        girthGear.setDpsFunction([&game](const nlohmann::json& b) { return tob::buildDps(game, b); });
        const QString preview = girthGear.dpsTooltip(98);
        const bool worn = girthGear.wear("Chest", 98);
        const auto& eq = girth["equipped"];
        int voraxWorn = 0;
        for (const auto& it : girth["items"])
            if (it.value("craft", nlohmann::json::object()).value("kind", "") == "vorax") ++voraxWorn;
        check(preview.contains("takes off the Vorax Gear in Ring 2") && worn && eq.value("Chest", 0LL) == 98 &&
                  !eq.contains("Ring 2") && voraxWorn == 1,
              "wearing a Vorax item takes off the other worn Vorax item");
    }
    // Every tier box is one size, T0+ too (owner, 2026-10-31: a wider T0+ box looked silly).
    check(tierBox("T0+", tierColor(0)).size() == tierBox("T0", tierColor(0)).size() &&
              tierBox("T1", tierColor(1)).size() == tierBox("T0", tierColor(0)).size(),
          "tier boxes are all one size");
    {
        // The Gear tab's inventory has a search box too: name or line words.
        const int all = cardTab.inventoryShown();
        cardTab.searchInventory("vorax");
        const int voraxShown = cardTab.inventoryShown();
        cardTab.searchInventory("block ratio");
        const int blockShown = cardTab.inventoryShown();
        cardTab.searchInventory("");
        std::printf("    inventory search: %d shown, vorax %d, block ratio %d\n", all, voraxShown, blockShown);
        check(voraxShown > 0 && voraxShown < all && blockShown > 0 && blockShown < all && cardTab.inventoryShown() == all,
              "the inventory's search box filters by name or affix");
        // A wand picked in the New item window opens in the Crafter.
        NewItemWizard wizard(data, [&](const nlohmann::json& item) { return cardTab.cardForItem(item); });
        wizard.chooseKind("Crafted Item");
        wizard.chooseSlot("Weapon");
        wizard.chooseType("Wand");
        const bool picked = wizard.chooseItem("Headless Cleric Wand");
        const nlohmann::json chosen = wizard.item();
        CraftDialog craft(data, wizard.craftSlot(), chosen);
        const std::string craftedLines = craft.item()["lines"].dump();
        const ItemCard hover = cardTab.cardForItem(chosen);
        // The crafting board, as the game's (owner's screenshots, 2026-10-31): a slot's possible affixes with
        // their range up to T1 ("+(28-180) Max Mana"), greyed with the game's reasons; at most 2 Advanced;
        // Ultimate affixes only on Priceless gear. T0 is a tier option on Priceless bases (no upgrade arrow).
        {
            CraftDialog board(data, "Main Hand", chosen);
            auto find = [](const std::vector<CraftDialog::Possible>& list, const QString& start) {
                for (const auto& p : list)
                    if (p.text.startsWith(start)) return p;
                return CraftDialog::Possible{};
            };
            const auto prefixes = board.possibleAffixes(0);
            const auto mana = find(prefixes, "+(28-180) Max Mana");
            const auto pen = find(prefixes, "+(5-25)% Armor DMG");
            const bool set = board.setAffix(0, mana.family);
            const QString slot0 = board.slotText(0);
            const auto again = find(board.possibleAffixes(1), "+(28-180) Max Mana");
            bool t0 = false;
            for (QComboBox* c : board.findChildren<QComboBox*>())
                if (c->findData("0") >= 0 && c->findData("1") >= 0 && c->currentData().toString() == "1") t0 = true;
            // Two Advanced affixes leave none for a third slot.
            std::vector<long long> advanced;
            for (const auto& p : board.possibleAffixes(3))
                if (p.library == "Advanced" && p.enabled) advanced.push_back(p.family);
            const bool two = advanced.size() >= 2 && board.setAffix(3, advanced[0]) && board.setAffix(4, advanced[1]);
            int greyed = 0, open = 0;
            for (const auto& p : board.possibleAffixes(5))
                if (p.library == "Advanced") (p.enabled ? open : greyed)++;
            nlohmann::json lower = chosen;
            lower["craft"]["ilvl"] = 86;
            CraftDialog notPriceless(data, "Main Hand", lower);
            const auto locked = find(notPriceless.possibleAffixes(0), "+(5-25)% Armor DMG");
            std::printf("    board: %s %s %s | %s | %s | advanced greyed %d open %d | %s\n", qPrintable(mana.text),
                        qPrintable(mana.highest), qPrintable(mana.library), qPrintable(pen.library), qPrintable(slot0),
                        greyed, open, qPrintable(locked.why));
            check(mana.family != 0 && mana.highest == "T1" && mana.library == "Basic" && mana.enabled &&
                      pen.library == "Ultimate" && pen.enabled && set && slot0 == "+180 Max Mana" &&
                      !again.enabled && again.why == "The same type of affix already exists" && t0 && two &&
                      greyed > 0 && open == 0 && !locked.enabled && locked.why == "Unlocks at Item Lv. 100",
                  "the crafting board: possible affixes, ranges, the game's limits; T0 a tier option");
            // "Tier:" lists each affix at the tier picked (owner, 2026-10-31); picking takes that tier.
            const auto t3 = find(board.possibleAffixes(1, "3"), "+(73-90) Max Mana");
            const auto armorPen3 = find(board.possibleAffixes(1, "3"), "+(7-11)% Armor DMG");
            const bool atT3 = board.setAffix(1, armorPen3.family, "3");
            const QString slot1 = board.slotText(1);
            // The Sequence slot opens the weapon type's Sequences; the Blending slot (belts) the talents.
            board.selectSlot(6);
            board.setPickerTab(1);
            const QStringList advancedSequences = board.pickerLines();
            board.setPickerTab(0);
            const QStringList intermediate = board.pickerLines();
            if (!intermediate.isEmpty()) board.pickLine(intermediate.first().left(20));
            const QString sequence = board.slotText(6);
            int sequenceTier = -1;
            for (const auto& r : board.cardRows())
                if (r.kind == "tower") sequenceTier = r.tier;
            // Base affixes are slots too (owner, 2026-10-31): two on Priceless gear, picked from the list.
            board.selectSlot(9);   // the second while the first is empty: fills the first
            const QStringList bases = board.pickerLines();
            if (bases.size() > 1) board.pickLine(bases.at(1).left(20));
            const QString base1 = board.slotText(8), base2 = board.slotText(9);
            board.selectSlot(8);
            if (!bases.isEmpty()) board.pickLine(bases.at(0).left(20));
            const QString base1b = board.slotText(8);
            std::printf("    sequence tier %d | bases %d: %s / %s -> %s\n", sequenceTier, int(bases.size()),
                        qPrintable(base1), qPrintable(base2), qPrintable(base1b));
            check(sequenceTier == 1 && bases.size() > 1 && base1 != "Empty affix" && base2 == "Empty affix" &&
                      base1b != base1 && board.slotText(9) == "Empty affix",
                  "base affix slots; an Intermediate Sequence takes T1's colour");
            CraftDialog belt(data, "Belt", {{"slot", "Belt"}, {"craft", {{"kind", "crafted"}, {"type", "Belt"},
                                                                         {"base", "Elder Sage Girdle"}, {"ilvl", 100}}}});
            belt.selectSlot(7);
            belt.setPickerTab(1);
            const QStringList core = belt.pickerLines();
            belt.pickLine("Bunch");
            const QString blend = belt.slotText(7);
            belt.selectSlot(7);
            belt.setPickerTab(2);
            const QStringList aromatic = belt.pickerLines();
            belt.setPickerTab(0);
            const QStringList medium = belt.pickerLines();
            std::printf("    tier 3: %s %s | %s | sequences %d+%d -> %s | blends %d/%d/%d -> %s\n", qPrintable(t3.text),
                        qPrintable(t3.highest), qPrintable(slot1), int(intermediate.size()), int(advancedSequences.size()),
                        qPrintable(sequence.left(40)), int(medium.size()), int(core.size()), int(aromatic.size()),
                        qPrintable(blend));
            // Max Mana is greyed at T3 here: slot 0 already holds it.
            check(t3.highest == "T3" && !t3.enabled && atT3 && slot1.contains("Armor DMG") && !slot1.startsWith("+25") &&
                      !intermediate.isEmpty() && !advancedSequences.isEmpty() && sequence != "Empty affix" &&
                      blend == "Bunch" && !aromatic.isEmpty() && aromatic.join(" ").contains("Thrice Lucky") &&
                      !medium.isEmpty() && !medium.join(" ").contains("Bunch") && core.join(" ").contains("Bunch"),
                  "the board's Tier:, and its Sequence and Blending pickers");
        }
        check(picked && wizard.craftSlot() == "Main Hand" &&
                  chosen["craft"].value("base", "") == "Headless Cleric Wand" &&
                  craftedLines.find("+40% Spell Damage") != std::string::npos && hover.typeLine == "Wand(One-Handed)",
              "a base picked in New item opens in the Crafter");
    }
    // A legendary takes 1 base affix, its Mutation's Corrosion Base; only gloves made from First Aember take
    // up to 4 (owner, 2026-10-31).
    for (auto& it : mia2["inventory"])
        if (it.value("id", 0LL) == 9) {   // Israfel's Laws, not made from First Aember
            const nlohmann::json saved = it;
            it["craft"]["corrosion"] = "mutation";
            it["craft"]["legendary"]["mutation"] = {{"text", ""}, {"values", nlohmann::json::array()}};
            CraftDialog mutate(data, "Gloves", it);
            QComboBox* pick = nullptr;
            for (QComboBox* c : mutate.findChildren<QComboBox*>())
                if (c->itemText(0) == "(None)" && c->count() > 1 && c->isVisibleTo(&mutate)) pick = c;
            if (pick) pick->setCurrentIndex(1);
            it = mutate.item();
            const ItemCard mutated = cardTab.cardFor(9);
            std::printf("    mutated laws: %s\n", mutated.headings.count(2) ? qPrintable(mutated.headings.at(2)) : "-");
            check(pick && mutated.headings.at(2) == "Base Affix (1/1)", "a legendary's Mutation is 1 of 1 base affix");
            it = saved;
        }
    // With no slot saved, grafts fill the free prefix slots, then the suffixes: Mia's Digits (2 prefixes,
    // 2 suffixes, 2 grafts) is 3/3 and 3/3.
    const ItemCard digits = cardTab.cardFor(17);
    check(digits.headings.at(5) == "Pre-fix (3/3)" && digits.headings.at(6) == "Suffix (3/3)",
          "a graft with no saved slot takes a free one");
}

// The Gear tab's item cards, as the game's (owner's screenshots, 2026-10-31): the base's own line plain, a
// base affix purple, T0 lines red and T1 orange; a Vorax limb's base affix red, its T2 line purple, its graft
// named after the legendary. Wearing moves an item between slots and back to the inventory.
void checkItemCards(const Selftest& self) {
    const CraftData& data = self.data;
    const std::filesystem::path& dataDir = self.dataDir;
    nlohmann::json mia2 = readJson(dataDir / "builds" / "Mia_Sage_2.json");
    GearEditor cardTab(data);
    cardTab.setBuild(&mia2);
    auto marker = [](const ItemCard& card, const QString& start) -> QColor {
        for (const ItemCard::Row& r : card.rows)
            if (r.text.startsWith(start)) return r.marker.isValid() ? r.marker : QColor(Qt::transparent);
        return {};
    };
    const ItemCard neck = cardTab.cardFor(2);    // Sacrificer's Necklace, in the inventory
    const ItemCard chest = cardTab.cardFor(10);  // Vorax Limb: Chest, in the inventory
    const ItemCard helm = cardTab.cardFor(1);   // Malign Embrace, in the inventory
    std::printf("    necklace: %s, %s, %d rows\n    chest: %s, %s\n", qPrintable(neck.name), qPrintable(neck.typeLine),
                int(neck.rows.size()), qPrintable(chest.name), qPrintable(chest.typeLine));
    // Crafted gear's colour by its affixes (owner, 2026-10-31): 6 pink ("crafted"), 3-5 purple, 0-2 teal.
    const ItemCard bare = cardTab.cardForItem(
        {{"slot", "Helmet"}, {"craft", {{"kind", "crafted"}, {"type", "INT Helmet"}, {"ilvl", 100}}}});
    check(bare.rarity == "base", "a crafted item with no affixes is grey, as in the New item wizard");
    check(neck.rarity == "crafted" && neck.typeLine == "Necklace(Neck)" && neck.requiredLevel == 86 &&
              marker(neck, "+24 Intelligence") == QColor(Qt::transparent) &&
              marker(neck, "+88 Max Energy Shield") == tierColor(2) && marker(neck, "+433 Max") == tierColor(0) &&
              marker(neck, "+19% Aura Effect") == tierColor(1) && marker(neck, "Gains Spell Aggression") == tierColor(1) &&
              std::any_of(neck.rows.begin(), neck.rows.end(),
                          [](const ItemCard::Row& r) { return r.text.contains('\n'); }) &&
              chest.rarity == "vorax" && chest.wornIn.isEmpty() && chest.typeLine == "Vorax Gear(Chest)" &&
              marker(chest, "+20% Block Ratio") == tierColor(0) && marker(chest, "+13% Aura Effect") == tierColor(2) &&
              marker(chest, "Silent Avowal:Absolve My Sin").isValid() &&
              cardTab.cardFor(20).rarity == "ultimate" &&   // Lone Walker's Boots
              helm.rarity == "legendary" && helm.typeLine == "INT Helmet(Helmet)" && helm.wornIn.isEmpty() &&
              marker(helm, "+2 Max Tangle Quantity") == tierColor(1) && cardTab.cardFor(16).wornIn == "L",
          "item cards show the base line plain and each modifier with its tier's colour");
    // The game's sections (owner's screenshots): the defence total first ("392 Max Energy Shield" for 120 + 272,
    // the implicit not shown on its own); a Mutation and the base affixes, then the TOWER Sequence, then the
    // Blending Ritual by name, each before the rest. Corroded legendary lines are red with purple text.
    const ItemCard laws = cardTab.cardFor(9), boots = cardTab.cardFor(8), notes = cardTab.cardFor(18),
                   wand = cardTab.cardFor(12);
    const auto purple = [&](const ItemCard& card, const QString& start) {
        const int i = at(card, start);
        return i >= 0 && card.rows[i].textColor.isValid();
    };
    check(helm.rows.at(0).text == "392 Max Energy Shield" && at(helm, "+120 gear") < 0 &&
              laws.rows.at(0).text == "470 Max Energy Shield" && marker(laws, "+33% Blessing Duration") == tierColor(0) &&
              purple(laws, "+33% Blessing Duration") && purple(laws, "+4% Critical Strike Damage") &&
              !purple(laws, "+350 gear Energy Shield") && marker(laws, "+350 gear") == tierColor(1) &&
              boots.typeLine == "DEX Boots(Feet)" && boots.rows.at(0).text == "1615 Evasion" &&
              at(boots, "Has Hasten") >= 0 && at(boots, "Has Hasten") < at(boots, "You have a Lv. 20") &&
              marker(boots, "Has Hasten") == tierColor(0) && purple(boots, "Has Hasten") &&
              notes.typeLine == "Belt(Waist)" && at(notes, "Affliction") >= 0 && notes.rows[at(notes, "Affliction")].ritual &&
              at(notes, "Affliction") < at(notes, "+27% Max Life") && at(notes, "[Affliction]") < 0 &&
              wand.typeLine == "Wand(One-Handed)" && marker(wand, "+1 to Max Tenacity") == tierColor(0) &&
              marker(wand, "+5% Armor DMG") == tierColor(1) &&
              at(wand, "+5% Armor DMG") < at(wand, "The Main Skill is supported") &&
              at(wand, "The Main Skill is supported") < at(wand, "+22% Armor DMG"),
          "item cards follow the game's sections: defence total, base affixes, Sequence, Blending, then the rest");
    // Changing a worn belt's Blending Ritual in the Crafter changes its lines (owner, 2026-10-31: the DPS did
    // not move).
    {
        const nlohmann::json* belt = nullptr;
        for (const auto& it : mia2["inventory"])
            if (it.value("id", 0LL) == mia2["equipped"]["Belt"].get<long long>()) belt = &it;
        CraftDialog reblend(data, "Belt", *belt);
        QComboBox* blend = nullptr;
        for (QComboBox* c : reblend.findChildren<QComboBox*>())
            if (c->findText("[Bunch]", Qt::MatchStartsWith) >= 0) blend = c;
        if (blend) blend->setCurrentIndex(blend->findText("[Bunch]", Qt::MatchStartsWith));
        const nlohmann::json reblended = reblend.item();
        std::printf("    reblended belt: %s\n", reblended["lines"].dump().c_str());
        const std::string lines = reblended["lines"].dump();
        check(blend && lines.find("[Bunch]") != std::string::npos && lines.find("[Affliction]") == std::string::npos &&
                  reblended["craft"]["blending"].value("text", "").starts_with("[Bunch]"),
              "a legendary belt's Blending Ritual can be changed in the Crafter");
    }
    // A legendary's board (owner, 2026-10-31: the same style as crafting): its lines in the game's order, the base
    // line plain, the rest T1 (T0 corroded); picking a line shows its editor alone.
    for (const auto& it : mia2["inventory"])
        if (it.value("id", 0LL) == 15) {   // Immolating World
            CraftDialog world(data, "Amulet", it);
            const QStringList lines = world.legendaryBoardLines();
            world.selectLegendaryLine(static_cast<int>(lines.size()) - 1);
            QListWidget* pick = nullptr;   // the random line's choices: shown with its line
            for (QListWidget* c : world.findChildren<QListWidget*>("legendaryChoiceList"))
                if (!c->findItems("+(6", Qt::MatchStartsWith).isEmpty()) pick = c;
            const bool pickShown = pick && !pick->isVisibleTo(&world) && pick->parentWidget()->isVisibleTo(&world);   // its rows
            world.selectLegendaryLine(1);
            const bool pickHidden = pick && !pick->parentWidget()->isVisibleTo(&world);
            std::printf("    legendary board: %s\n", qPrintable(lines.join(" / ").left(200)));
            check(lines.size() == 5 && lines[0] == "+24 Intelligence" && lines[1].startsWith("Replaces the Main Skill") &&
                      lines[4].startsWith("+7% additional Cold Damage") && pickShown && pickHidden,
                  "a legendary's board: lines in the game's order, one line's editor at a time");
        }
    // A legendary's random line sits where the game shows it (tlidb's card, legendaries.json random_at): last
    // on Immolating World, first on Lone Walker's Boots (owner, 2026-10-31: the order was wrong).
    {
        const ItemCard world = cardTab.cardFor(15);
        check(at(world, "+7% additional Cold Damage") > at(world, "Bonuses to Max Stacks") &&
                  at(world, "Replaces the Main Skill") < at(world, "Triggers a Main Skill") &&
                  at(boots, "You have a Lv. 20") < at(boots, "+50% Movement Speed"),
              "a legendary's random line sits among its lines where the game shows it");
    }
    checkItemDetails(self, cardTab, mia2);
    // Every blend shows the pot, a plain one with no ritual name too (owner, 2026-10-31: Frail had a diamond).
    for (auto& it : mia2["inventory"])
        if (it.value("id", 0LL) == 18) {
            const nlohmann::json saved = it;
            it["craft"]["blending"]["text"] = "Inflicts Frail when dealing Spell Damage";
            const ItemCard frail = cardTab.cardFor(18);
            const int row = at(frail, "Inflicts Frail");
            check(row >= 0 && frail.rows[row].ritual && !frail.rows[row].ultimate && at(frail, "Inflicts Frail") < at(frail, "+27% Max Life"),
                  "a blend with no ritual name shows its line with the gold pot");
            it = saved;
        }
    const long long ring1 = mia2["equipped"]["Ring 1"].get<long long>(), ring2 = mia2["equipped"]["Ring 2"].get<long long>();
    // A worn item dragged onto the inventory is taken off; an inventory item dropped there stays where it is.
    {
        TileGrid* bag = nullptr;
        for (QWidget* w : cardTab.findChildren<QWidget*>())
            if (auto* g = dynamic_cast<TileGrid*>(w)) bag = g;
        auto dropOnBag = [&](long long id) {
            QMimeData mime;
            mime.setData("application/x-tob-item", QByteArray::number(id));
            QDragEnterEvent enter(QPoint(5, 5), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(bag, &enter);
            if (!enter.isAccepted()) return false;
            QDropEvent drop(QPointF(5, 5), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(bag, &drop);
            return true;
        };
        long long loose = 0;
        for (const auto& it : mia2["inventory"]) {
            const long long id = it.value("id", 0LL);
            bool isWorn = false;
            for (const auto& [slot, wornId] : mia2["equipped"].items()) isWorn = isWorn || wornId.get<long long>() == id;
            if (!isWorn) loose = id;
        }
        const bool tookOff = bag && dropOnBag(ring1) && !mia2["equipped"].contains("Ring 1");
        const bool looseRefused = bag && loose && !dropOnBag(loose);
        cardTab.wear("Ring 1", ring1);
        check(tookOff && looseRefused && mia2["equipped"].value("Ring 1", 0LL) == ring1,
              "dragging a worn item to the inventory takes it off");
    }
    const bool moved = cardTab.wear("Ring 2", ring1);   // a drop from one ring slot onto the other
    const bool helmetOnRing = cardTab.wear("Ring 1", 1);
    const bool off = cardTab.wear("Ring 2", 0);
    check(moved && !helmetOnRing && off && !mia2["equipped"].contains("Ring 1") && !mia2["equipped"].contains("Ring 2") &&
              std::none_of(mia2["items"].begin(), mia2["items"].end(),
                           [&](const nlohmann::json& i) { return i.value("id", 0LL) == ring2; }),
          "wearing an item moves it out of its old slot; a helmet does not go on a finger");
    // The game's pictures (scraper `images`) are not in git; with them, a Vorax limb has its own (tlidb's hover).
    if (!gearImage("Malign Embrace").isNull())
        check(!chest.picture.isNull() && !helm.picture.isNull() && !neck.picture.isNull() &&
                  !notes.rows[at(notes, "Affliction")].ultimate && isUltimateRitual("Thrice Lucky"),
              "Vorax limbs, legendaries and crafted bases have their pictures; Thrice Lucky is an Ultimate "
              "ritual (red pot), Affliction not");
}

// Settings > Default roll (xhongi on Discord; owner, 2026-12-24): a newly picked affix starts that far up its range; what
// is saved keeps its rolls, and a saved line without one stays at its top.
void checkDefaultRoll(const CraftData& data) {
    const QString life = QString::fromUtf8("+(43–60) Max Life"), loss = QString::fromUtf8("(-30–-6)% Movement Speed");
    const nlohmann::json fresh = {{"kind", "legendary"}, {"legendary", {{"name", "Malign Embrace"}}}};
    const nlohmann::json top = craft(data, "Chest", fresh);
    nlohmann::json bare = top["craft"];   // as an import that found no rolls
    for (auto& l : bare["legendary"]["lines"]) l.erase("values");

    defaultroll::setPercent(70);
    RollEditor roll;
    roll.setText(life);
    check(roll.resolved() == "+55 Max Life" && RollEditor::resolve(loss, RollEditor::defaults(loss)) == "-13% Movement Speed",
          "at 70% a new line's roll is 70% up its range");
    roll.setText(life, {50.0});
    const bool kept = roll.resolved() == "+50 Max Life";
    roll.setText(life, {});
    check(kept && roll.resolved() == "+60 Max Life", "a saved roll stays, and a saved line without one is at its top");
    const nlohmann::json lower = craft(data, "Chest", fresh);
    check(lower["lines"].size() == top["lines"].size() && lower["lines"] != top["lines"], "a new legendary starts at the default roll");
    check(craft(data, "Chest", top["craft"])["lines"] == top["lines"] && craft(data, "Chest", bare)["lines"] == top["lines"],
          "a saved legendary opens as it was");
    defaultroll::setPercent(100);
    check(craft(data, "Chest", lower["craft"])["lines"] == lower["lines"] && craft(data, "Chest", fresh)["lines"] == top["lines"],
          "back at 100%, new ones start at the top and saved ones stay");
}

// A roll slider whose own change re-sets its editor (the Pact page's Fate rolls) must survive: the same text moves
// the slider in place, other text replaces it only after the signal returns. Before, the slider was deleted inside
// its valueChanged and its timer later fired at freed memory.
void checkRollSlider() {
    RollEditor roll;
    const QString line = "+(10-20)% Slow Effect Mitigation";
    roll.setText(line);
    int resets = 0;
    QObject::connect(&roll, &RollEditor::changed, &roll, [&] {
        ++resets;
        roll.setText(line, roll.values());
        if (resets == 2) roll.setText("+(1-5)% Movement Speed");
    });
    QSlider* slider = roll.findChild<QSlider*>();
    slider->setValue(7);
    check(resets == 1 && roll.findChild<QSlider*>() == slider && roll.resolved() == "+17% Slow Effect Mitigation",
          "a Fate roll set from its own slider keeps the slider and its value");
    slider->setValue(3);
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    const auto sliders = roll.findChildren<QSlider*>();
    check(resets == 2 && sliders.size() == 1 && roll.resolved().contains("Movement Speed"),
          "a roll replaced from its own slider swaps the slider after the signal");
}

// The affix tabs (Basic, Advanced, Ultimate) are drawn as soon as the Crafter opens, as after a click on a slot: they were
// blank until then (xhongi on Discord, 2026-12-23). A new item and a saved one.
void checkTabsOnOpen(const CraftData& data, const nlohmann::json& mia) {
    auto shown = [] {
        for (int i = 0; i < 10; ++i) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(5);
        }
    };
    auto opens = [&](const QString& slot, const nlohmann::json& item, const char* what) {
        CraftDialog dialog(data, slot, item);
        dialog.show();
        shown();
        auto* tabs = dialog.findChild<QTabBar*>();
        const int slotShown = dialog.selectedSlot();
        const QImage opened = tabs->grab().toImage();
        const int height = tabs->height();
        dialog.selectSlot(slotShown);
        shown();
        check(height > 0 && opened == tabs->grab().toImage(), std::string("the affix tabs show as the Crafter opens: ") + what);
    };
    opens("Chest", nlohmann::json::object(), "a new item");
    for (const auto& item : mia["inventory"])
        if (item.contains("craft") && item["craft"].value("kind", "") != "legendary") {
            opens(QString::fromStdString(item.value("slot", "")), item, "a saved item");
            break;
        }
}

// The list of affixes to pick shows every line of each row, and scrolls when they do not fit. Right after a change of tab
// it was laid out as if empty, its rows squeezed into the view until later events (a Vorax Limb's three-line Infiltration
// suffixes, 2026-12-25): so the rows are measured with no events run, after one round and once settled.
void checkPickRowHeights(const CraftData& data) {
    CraftDialog dialog(data, "Chest", {{"slot", "Chest"}, {"craft", {{"kind", "vorax"}, {"type", "Vorax Limb: Chest"}, {"ilvl", 100}}}});
    dialog.resize(1280, 860);
    dialog.show();
    QApplication::processEvents();
    dialog.selectSlot(3);
    dialog.setPickerTab(0);
    // With an affix in the slot, its roll takes room from the list.
    for (const QString& line : dialog.pickerLines()) {
        dialog.pickLine(line);
        if (dialog.slotText(3) != "Empty affix") break;
    }
    int threeLines = 0;
    auto whole = [&](const char* when) {
        int rows = 0, wrong = 0;
        threeLines = 0;
        for (const PickRow* row : dialog.findChildren<PickRow*>()) {
            if (!row->isVisible()) continue;
            ++rows;
            threeLines += row->text().count('\n') >= 2;
            if (row->height() == row->heightForWidth(row->width())) continue;
            ++wrong;
            std::printf("    %s: %d px high for %d: %s\n", when, row->height(), row->heightForWidth(row->width()),
                        row->text().section('\n', 0, 0).toUtf8().constData());
        }
        return rows > 0 && wrong == 0;
    };
    dialog.setPickerTab(1);
    const bool atOnce = whole("at once");
    QApplication::processEvents();
    const bool soon = whole("after one round");
    if (const char* shot = env("TOB_PICKROW_SHOT")) dialog.grab().save(shot);   // dev: the list as first painted
    for (int i = 0; i < 5; ++i) QApplication::processEvents();
    const bool settled = whole("settled");
    const PickRow* row = dialog.findChild<PickRow*>();
    const QWidget* list = row ? row->parentWidget() : nullptr;
    check(atOnce && soon && settled && threeLines >= 3, "the affixes to pick show all their lines as soon as the list changes");
    check(list && list->height() > list->parentWidget()->height(), "a list of affixes too long for its room scrolls");
}

// The Priceless look (owner, 2026-12-30): crafted gear of item level 100 has the game's colour, rings and frame on its tile and
// its card, and "- Priceless" behind its name there, never in the item; below 100, legendaries and Vorax gear are as they were.
// Dev: TOB_PRICELESS_SHOT=<folder> saves the pictures, to hold beside the owner's.
void checkPricelessLook(const CraftData& data) {
    struct Sample { const char *slot, *type, *base; int prefixes, suffixes; const char* rarity; };
    static const Sample kSamples[] = {{"Ring 1", "Ring", "Punished Lightning Ring", 0, 1, "magic"},
                                      {"Main Hand", "Pistol", "War Ender's Boomstick", 0, 0, "base"},
                                      {"Ring 1", "Ring", "Perishing Inferno Flame Ring", 3, 3, "crafted"},
                                      {"Main Hand", "Two-Handed Sword", "Sky Severing Sword", 2, 1, "rare"}};
    const auto make = [&](const Sample& s, int level) {
        nlohmann::json block = {{"kind", "crafted"}, {"type", s.type}, {"base", s.base}, {"ilvl", level}, {"corrosion", "none"},
                                {"base_affixes", nlohmann::json::array()}};
        for (const auto& [key, wanted] : {std::pair{"prefixes", s.prefixes}, std::pair{"suffixes", s.suffixes}}) {
            block[key] = nlohmann::json::array();
            std::set<long long> had;
            for (const auto& row : data.gearTypes[s.type][key])
                if (static_cast<int>(had.size()) < wanted && row.value("tier", "") == "1" && row.value("library", "") != "Ultimate" &&
                    had.insert(row.value("family", 0LL)).second)
                    block[key].push_back({{"family", row["family"]}, {"tier", "1"}, {"upgrade", 0}});
        }
        return craft(data, s.slot, block);
    };
    const char* shot = env("TOB_PRICELESS_SHOT");
    const QFont font = QApplication::font();
    if (shot) QApplication::setFont(QFont("Segoe UI", 9));   // as the app has it on Windows
    GearEditor editor(data);
    nlohmann::json none = {{"inventory", nlohmann::json::array()}, {"equipped", nlohmann::json::object()}};
    editor.setBuild(&none);
    ItemCardPopup popup;
    const auto titleOf = [&] {
        const auto labels = popup.findChildren<QLabel*>();
        return labels.isEmpty() ? QString() : labels.front()->text();
    };
    const auto lightness = [](const QImage& picture, double x, double y) {
        return picture.pixelColor(static_cast<int>(x * (picture.width() - 1)), static_cast<int>(y * (picture.height() - 1))).lightness();
    };
    bool look = true, plain = true, saved = true;
    for (const Sample& s : kSamples)
        for (const int level : {100, 86}) {
            const nlohmann::json item = make(s, level);
            const nlohmann::json before = item;
            const ItemCard card = editor.cardForItem(item);
            popup.showCard(card, QRect(0, 0, 10, 10));
            const QImage picture = popup.grab().toImage();
            ItemTile tile;
            tile.setPalette(QPalette(QColor("#171b21")));
            editor.fillTile(&tile, 1, item);
            const QImage tilePicture = tile.grab().toImage();
            const QString name = QString::fromStdString(s.base);
            // the spark on the notch, at the top centre: only the look has it
            const int cardSpark = lightness(picture, 0.5, 4.0 / picture.height()), tileSpark = lightness(tilePicture, 0.5, 5.0 / tilePicture.height());
            std::printf("    %s, level %d: %s, \"%s\", light at the notch %d and %d\n", s.base, level, qPrintable(card.rarity), qPrintable(titleOf()), cardSpark, tileSpark);
            if (level == 100) look = look && card.rarity == s.rarity && card.priceless && tile.priceless() && titleOf() == name + "- Priceless" && cardSpark > 150 && tileSpark > 150;
            else plain = plain && card.rarity == s.rarity && !card.priceless && !tile.priceless() && titleOf() == name && cardSpark < 100 && tileSpark < 100;
            saved = saved && item == before && item.dump().find("Priceless") == std::string::npos && card.name == name;
            if (shot) {
                const QString file = QString("%1/%2_%3").arg(shot, s.rarity).arg(level);
                popup.grab().save(file + "_card.png");
                tile.grab().save(file + "_tile.png");
            }
        }
    // A long name wraps beside the picture, not over it.
    ItemCard longName = editor.cardForItem(make(kSamples[2], 100));
    longName.name = "Perishing Inferno Flame Ring of the Forgotten Netherrealm";
    longName.picture = QPixmap(64, 64);
    longName.picture.fill(Qt::red);
    popup.showCard(longName, QRect(0, 0, 10, 10));
    const QLabel *title = nullptr, *art = nullptr;
    for (const QLabel* l : popup.findChildren<QLabel*>()) {
        if (l->text().endsWith("- Priceless")) title = l;
        if (!art && !l->pixmap().isNull()) art = l;
    }
    check(title && art && title->mapTo(&popup, title->rect().bottomRight()).x() < art->mapTo(&popup, QPoint(0, 0)).x() &&
              title->height() > title->fontMetrics().height() * 3 / 2,
          "a long name wraps clear of the item's picture");
    if (shot) {
        popup.grab().save(QString("%1/long_card.png").arg(shot));
        QApplication::setFont(font);
    }
    check(look, "gear of item level 100 has the Priceless look on its card and tile, in each rarity");
    check(plain, "gear below item level 100 looks as before");
    check(saved, "\"- Priceless\" is only shown: the item and its name stay as they were");

    // A tile filled again with another item loses it; so do an empty one, and one tinted to say "check this".
    ItemTile tile;
    editor.fillTile(&tile, 1, make(kSamples[0], 100));
    tile.setTint(QColor("#e8a03c"));
    const bool tinted = lightness(tile.grab().toImage(), 0.5, 5.0 / tile.height()) < 150;
    tile.setTint({});
    editor.fillTile(&tile, 1, make(kSamples[0], 86));
    const bool again = !tile.priceless();
    editor.fillTile(&tile, 1, make(kSamples[0], 100));
    tile.setEmpty("Ring");
    check(tinted && again && !tile.priceless(), "a tile keeps the look only while a level 100 item is on it");

    const nlohmann::json vorax = {{"slot", "Chest"}, {"craft", {{"kind", "vorax"}, {"type", "Vorax Limb: Chest"}, {"ilvl", 100}}}};
    const nlohmann::json legendary = {{"slot", "Helmet"}, {"craft", {{"kind", "legendary"}, {"legendary", {{"name", "Malign Embrace"}}}, {"ilvl", 100}}}};
    const nlohmann::json custom = {{"slot", "Helmet"}, {"name", "x"}, {"lines", nlohmann::json::array()}};
    check(!priceless::is(vorax) && !priceless::is(legendary) && !priceless::is(custom), "legendaries, Vorax gear and custom items keep their own look");
}

} // namespace

// Change base (owner, 2027-01-02): an item moves onto another base with its affixes, of its type or another of its slot.
// Dev: TOB_BASE_SHOT=<folder> saves the crafting window and the list of bases.
void checkChangeBase(const CraftData& data) {
    const auto family = [&](const char* type, const char* side, const QString& words) {
        for (const auto& r : data.gearTypes[type][side])
            if (r.value("tier", "") == "1" && familyKey(QString::fromStdString(r.value("text", ""))) == words) return r.value("family", 0LL);
        return 0LL;
    };
    const auto affix = [&](const char* type, const char* side, const QString& words, double value) {
        return nlohmann::json{{"family", family(type, side, words)}, {"tier", "1"}, {"upgrade", 0}, {"values", {value}}};
    };
    GearEditor gear(data);
    // +# Gear Armor is the STR Helmet's own; Max Life and Strength are on every helmet. The second prefix slot stays empty.
    const nlohmann::json item = {{"slot", "Helmet"}, {"id", 7}, {"energy", 40},
                                 {"craft", {{"kind", "crafted"}, {"type", "STR Helmet"}, {"base", "Old King's Crown"}, {"ilvl", 100}, {"corrosion", "none"},
                                            {"base_affixes", {{{"text", "+(54–74) Max Life"}, {"values", {60}}}}},
                                            {"prefixes", {affix("STR Helmet", "prefixes", "+# Max Life", 200), affix("STR Helmet", "prefixes", "+# Gear Armor", 2200)}},
                                            {"suffixes", nlohmann::json::array()}}}};
    CraftDialog dialog(data, "Helmet", item);
    dialog.setCardMaker([&](const nlohmann::json& i) { return gear.cardForItem(i); });
    const nlohmann::json before = dialog.item();
    const QStringList none = dialog.changeBase("STR Helmet", "Ranger's Broken Mask");
    nlohmann::json same = dialog.item();
    const bool renamed = same["name"] == "Ranger's Broken Mask" && same["craft"]["base"] == "Ranger's Broken Mask";
    same["craft"]["base"] = before["craft"]["base"];
    check(none.isEmpty() && renamed && same["craft"] == before["craft"] && same["energy"] == 40 && before["craft"]["prefixes"].size() == 2,
          "Change base: another base of the same type keeps everything else, Energy too");
    const std::string intBase = data.gearTypes["INT Helmet"]["bases"].back().value("name", "");
    const QStringList lost = dialog.changeBase("INT Helmet", QString::fromStdString(intBase));
    const nlohmann::json moved = dialog.item(), craft = moved["craft"];
    std::cout << "    change base: " << craft.dump() << "; left out " << lost.join(" / ").toStdString() << "\n";
    check(moved["name"] == intBase && craft["type"] == "INT Helmet" && craft["prefixes"].size() == 1 && craft["prefixes"][0]["tier"] == "1" &&
              craft["prefixes"][0]["family"] == family("INT Helmet", "prefixes", "+# Max Life") && craft["prefixes"][0]["values"][0] == 200.0 &&
              lost.contains("+2200 Gear Armor"),
          "Change base: on another gear type an affix moves to that type's own with its tier and roll, and what it lacks is named");
    dialog.undoHistory()->flush();
    dialog.undoHistory()->undo();
    check(dialog.item()["craft"]["type"] == "STR Helmet" && dialog.item()["craft"]["prefixes"] == before["craft"]["prefixes"],
          "Change base: Undo puts the gear type and its affixes back");
    // A one-handed weapon at its full Energy has a two-handed one's after the change.
    const auto weaponBase = [&](const char* type) { return QString::fromStdString(data.gearTypes[type]["bases"].back().value("name", "")); };
    CraftDialog sword(data, "Main Hand", gear.withFullEnergy({{"slot", "Main Hand"}, {"craft", {{"kind", "crafted"}, {"type", "One-Handed Sword"},
                                                                                      {"base", weaponBase("One-Handed Sword").toStdString()}, {"ilvl", 100}}}}));
    const int small = sword.item().value("energy", 0);
    sword.changeBase("Two-Handed Sword", weaponBase("Two-Handed Sword"));
    check(small == 61 && sword.item().value("energy", 0) == 122, "Change base: a full one-handed weapon made two-handed has all its Energy");
    // The list: this item's slot only, the rare bases of its type, its own one chosen; a limb's two limbs; no legendary.
    NewItemWizard list(data, [&](const nlohmann::json& i) { return gear.cardForItem(i); });
    list.showBases(dialog.baseTypes(), "STR Helmet", "Old King's Crown");
    CraftDialog limb(data, "Ring", {{"slot", "Ring"}, {"craft", {{"kind", "vorax"}, {"type", "Vorax Limb: Digits"}}}});
    NewItemWizard limbs(data, [&](const nlohmann::json& i) { return gear.cardForItem(i); });
    limbs.showBases(limb.baseTypes(), "Vorax Limb: Digits", "Vorax Limb: Digits");
    const auto framed = [](const NewItemWizard& w) {
        QStringList out;
        for (const ItemTile* t : w.page()->findChildren<ItemTile*>())
            if (!t->isHidden() && t->selected() && !t->accessibleName().isEmpty()) out << t->accessibleName();
        return out;
    };
    const bool own = list.itemNames().contains("Ranger's Broken Mask") && framed(list) == QStringList{"Old King's Crown"} && list.item().is_null() && !list.goBack();
    const auto strOnly = list.itemNames().size();
    const bool others = list.chooseType("INT Helmet") && list.itemNames().contains("Long Night Sorcerer's Mask") && list.chooseStat("") && list.itemNames().size() == 36;
    list.chooseType("STR Helmet");
    list.chooseItem("Ranger's Broken Mask");
    check(strOnly == 12 && own && others && list.item()["craft"]["type"] == "STR Helmet" && list.item()["craft"]["base"] == "Ranger's Broken Mask" &&
              limbs.itemNames() == QStringList{"Vorax Limb: Digits", "Vorax Aberrant Limb: Digits"} && framed(limbs) == QStringList{"Vorax Limb: Digits"} && !limbs.goBack(),
          "Change base: opens on the item's own bases, or a Vorax limb's two limbs, with the item's own framed");
    // A shield's other bases are those of what the off hand takes: shields and one-handed weapons.
    CraftDialog shield(data, "Off Hand", {{"slot", "Off Hand"}, {"craft", {{"kind", "crafted"}, {"type", "DEX Shield"}, {"base", "Lost Ranger's Light Shield"}, {"ilvl", 100}}}});
    NewItemWizard offHand(data, [&](const nlohmann::json& i) { return gear.cardForItem(i); });
    offHand.showBases(shield.baseTypes(), "DEX Shield", "Lost Ranger's Light Shield");
    const auto shields = offHand.itemNames().size();
    check(shields == 12 && offHand.typeNames() == shield.baseTypes() && offHand.typeNames().size() == 13 && !offHand.chooseStat("STR") && offHand.chooseType("Wand") &&
              offHand.itemNames().contains("Headless Cleric Wand") && framed(offHand).isEmpty(),
          "Change base: an off hand's types are its small pictures");
    if (const char* shot = env("TOB_BASE_SHOT")) {
        dialog.changeBase("INT Helmet", QString::fromStdString(intBase));
        for (auto [window, name] : {std::pair<QDialog*, const char*>{&dialog, "craft"}, {&list, "list"}}) {
            window->show();
            QApplication::processEvents();
            window->grab().save(QString("%1/%2.png").arg(shot, name));
            window->hide();
        }
    }
}

// A legendary's random line is picked from rows, as every other affix (owner, 2027-01-02), with a search when they are many.
void checkRandomRows(const CraftData& data) {
    const auto made = [&](const char* slot, const char* name) {
        return std::make_unique<CraftDialog>(data, slot, nlohmann::json{{"slot", slot}, {"name", name}, {"craft", {{"kind", "legendary"}, {"legendary", {{"name", name}}}}}});
    };
    const auto boots = made("Boots", "Lone Walker's Boots");
    auto* auras = boots->findChild<PickList*>();
    const bool four = auras && auras->findChildren<PickRow*>().size() == 4 && auras->row(0)->available();
    if (four) emit auras->row(1)->clicked();
    check(four && boots->item()["lines"].dump().find("Precise Cruelty") != std::string::npos && boots->legendaryBoardLines().join(" ").contains("Precise Cruelty"),
          "a click on a row takes that random affix");
    // Every legendary with random lines has a row for each option, and the longest list is searched.
    int lists = 0, most = 0;
    PickList* longest = nullptr;
    std::vector<std::unique_ptr<CraftDialog>> open;
    for (const auto& [slot, name] : {std::pair{"Belt", "Pantheon's Elegy"}, std::pair{"Amulet", "False God's Skin"}, std::pair{"Helmet", "Illusory Chimera"}, std::pair{"Chest", "Illusory Chimera"},
                                     std::pair{"Gloves", "Illusory Chimera"}, std::pair{"Boots", "Illusory Chimera"}, std::pair{"Amulet", "Illusory Chimera"}, std::pair{"Ring", "Illusory Chimera"}}) {
        auto d = made(slot, name);
        if (d->item().value("name", "") != name) continue;
        for (PickList* list : d->findChildren<PickList*>()) {
            const int rows = static_cast<int>(list->findChildren<PickRow*>().size());
            ++lists;
            if (rows > most) {
                most = rows;
                longest = list;
            }
        }
        open.push_back(std::move(d));
    }
    int found = 0;
    if (longest) {
        longest->search("critical");
        for (const PickRow* row : longest->findChildren<PickRow*>()) found += !row->isHidden();
    }
    std::cout << "    random affixes: " << lists << " lists, the longest " << most << " rows, " << found << " with critical\n";
    check(lists >= 8 && most == 65 && found > 0 && found < most, "a long list of random affixes has a search");
    if (const char* shot = env("TOB_NEWITEM_SHOT")) {
        const QFont font = QApplication::font();
        QApplication::setFont(QFont("Segoe UI", 9));
        for (const auto& [slot, name, line] : {std::tuple{"Boots", "Lone Walker's Boots", 1}, std::tuple{"Belt", "Pantheon's Elegy", 5}}) {
            const auto d = made(slot, name);
            d->show();
            d->selectLegendaryLine(line);
            QApplication::processEvents();
            d->grab().save(QString("%1/random_%2.png").arg(shot, slot));
        }
        QApplication::setFont(font);
    }
}

// A belt's Blending Ritual (owner, 2027-01-02): a legendary's is picked from the same board as a crafted one's, with a search.
void checkBlendBoard(const CraftData& data) {
    const auto belt = [&](nlohmann::json craft) { return std::make_unique<CraftDialog>(data, "Belt", nlohmann::json{{"slot", "Belt"}, {"craft", std::move(craft)}}); };
    const auto crafted = belt({{"kind", "crafted"}, {"type", "Belt"}, {"base", "Elder Sage Girdle"}, {"ilvl", 100}});
    const auto legendary = belt({{"kind", "legendary"}, {"legendary", {{"name", "Eternity"}}}});
    const bool closed = legendary->pickerLines().isEmpty();
    const QStringList lines = legendary->legendaryBoardLines();
    int all = 0;
    bool same = true;
    crafted->selectSlot(7);
    legendary->selectSlot(7);
    for (int tab = 0; tab < 3; ++tab) {
        crafted->setPickerTab(tab);
        legendary->setPickerTab(tab);
        same = same && crafted->pickerLines() == legendary->pickerLines();
        all += static_cast<int>(legendary->pickerLines().size());
    }
    check(closed && same && all == static_cast<int>(data.crafting["blending"].size()), "a legendary belt's Blending Rituals are picked from the crafted belts' board");
    for (CraftDialog* d : {crafted.get(), legendary.get()}) {
        d->searchBlends("bunch");
        const QStringList found = d->pickerLines();
        d->pickLine("Bunch");
        const bool picked = d->slotText(7) == "Bunch" && d->item()["craft"]["blending"].value("text", "").starts_with("[Bunch]");
        d->searchBlends("divine grace");
        const bool aromatic = d->pickerLines().size() == 1;
        d->setPickerTab(d == crafted.get() ? 0 : 2);   // a tab ends the search
        d->setPickerTab(1);
        check(found.size() >= 1 && found.size() < 5 && picked && aromatic && d->pickerLines().size() > 20, "the rituals' search looks in every tab, and a tab ends it");
    }
    legendary->undoHistory()->flush();
    legendary->undoHistory()->undo();
    const bool undone = !legendary->item()["craft"].contains("blending") && !legendary->pickerLines().isEmpty();
    legendary->undoHistory()->redo();
    legendary->selectLegendaryLine(1);
    check(undone && legendary->pickerLines().isEmpty() && legendary->legendaryBoardLines() == lines && legendary->slotText(7) == "Bunch", "Undo keeps the rituals open, and a line of the legendary closes them");
    const auto gloves = CraftDialog(data, "Gloves", {{"slot", "Gloves"}, {"craft", {{"kind", "legendary"}, {"legendary", {{"name", "First Aember"}}}}}}).pickerLines();
    check(gloves.isEmpty(), "no Blending on other legendaries");
    if (const char* shot = env("TOB_NEWITEM_SHOT")) {
        const QFont font = QApplication::font();
        QApplication::setFont(QFont("Segoe UI", 9));
        CraftDialog wand(data, "Main Hand", {{"slot", "Main Hand"}, {"craft", {{"kind", "crafted"}, {"type", "Wand"}, {"base", "Headless Cleric Wand"}, {"ilvl", 100}}}});
        wand.show();
        wand.selectSlot(6);
        for (const int tab : {0, 1}) {
            wand.setPickerTab(tab);
            wand.pickLine(wand.pickerLines().value(0));
            wand.grab().save(QString("%1/sequence_%2.png").arg(shot).arg(tab));
        }
        for (const char* kind : {"legendary", "crafted"}) {
            const auto d = belt(kind == std::string("legendary") ? nlohmann::json{{"kind", "legendary"}, {"legendary", {{"name", "Eternity"}}}}
                                                                 : nlohmann::json{{"kind", "crafted"}, {"type", "Belt"}, {"base", "Elder Sage Girdle"}, {"ilvl", 100}});
            d->show();
            const auto save = [&](const char* name) {
                QApplication::processEvents();
                d->grab().save(QString("%1/blend_%2_%3.png").arg(shot, kind, name));
            };
            save("closed");
            d->selectSlot(7);
            d->setPickerTab(1);
            d->pickLine("Bunch");
            save("core");
            d->setPickerTab(0);
            save("medium");
            d->searchBlends("life");
            save("search");
        }
        QApplication::setFont(font);
    }
}

// The New item window (owner's mockup, 2027-01-02): Crafted Item, Vorax Crafting or Legendary, then pictures.
void checkNewItemWindow(const CraftData& data) {
    GearEditor gear(data);
    NewItemWizard w(data, [&](const nlohmann::json& item) { return gear.cardForItem(item); });
    check(w.slotNames() == QStringList{"Helmet", "Chest", "Gloves", "Boots", "Belt", "Necklace", "Ring", "Spirit Ring", "Shield", "Weapon"} && !w.goBack(),
          "New item: ten slots, and no Back on the first page");
    // Crafted Item: every slot's bases, the highest level first, and the slot each opens the Crafter with.
    const std::map<QString, std::pair<int, QString>> want = {{"Helmet", {36, "Helmet"}}, {"Chest", {39, "Chest"}}, {"Gloves", {36, "Gloves"}}, {"Boots", {36, "Boots"}},
                                                             {"Belt", {12, "Belt"}}, {"Necklace", {19, "Amulet"}}, {"Ring", {27, "Ring"}}, {"Spirit Ring", {6, "Ring"}},
                                                             {"Shield", {36, "Off Hand"}}, {"Weapon", {20, "Main Hand"}}};
    std::map<std::string, std::pair<int, int>> level;   // lowest and highest: three names are two bases each
    for (const auto& type : data.gearTypes)
        if (type.is_object() && type.contains("bases"))
            for (const auto& b : type["bases"]) {
                const int at = b.value("level", 0);
                auto& range = level.emplace(b.value("name", ""), std::pair{at, at}).first->second;
                range = {std::min(range.first, at), std::max(range.second, at)};
            }
    QStringList wrong;
    int weaponTypes = 0;
    for (const QString& slot : w.slotNames()) {
        w.chooseKind("Crafted Item");
        w.chooseSlot(slot);
        for (const QString& type : slot == "Weapon" ? w.typeNames() : QStringList{QString()}) {
            if (!type.isEmpty()) ++weaponTypes;
            if (!type.isEmpty() && !w.chooseType(type)) wrong << type;
            const QStringList names = w.itemNames();
            for (const ItemTile* t : w.picker()->scroll()->findChildren<ItemTile*>())
                if (!t->isHidden() && t->caption().isEmpty()) wrong << t->accessibleName() + " without its name";
            if (names.size() != want.at(slot).first) wrong << QString("%1 %2: %3").arg(slot, type).arg(names.size());
            for (int i = 1; i < names.size(); ++i)
                if (level[names[i - 1].toStdString()].second < level[names[i].toStdString()].first) wrong << names[i] + " out of order";
            w.chooseItem(names.value(0));
            if (w.craftSlot() != want.at(slot).second || w.item().value("slot", "") != want.at(slot).second.toStdString() || w.item()["craft"]["ilvl"] != 100) wrong << slot;
            const bool armour = QStringList{"Helmet", "Chest", "Gloves", "Boots", "Shield"}.contains(slot);
            if (w.chooseStat("INT") != armour) wrong << slot + "'s stat filter";
            if (armour) {
                for (const QString& name : w.itemNames()) {
                    w.chooseItem(name);
                    if (!w.item()["craft"].value("type", "").starts_with("INT ")) wrong << name;
                }
                if (w.itemNames().size() >= names.size() || w.itemNames().isEmpty()) wrong << slot + "'s INT bases";
            }
        }
    }
    check(wrong.isEmpty() && weaponTypes == 19, ("New item: each slot's bases, highest level first, with the Armor / Evasion / Energy Shield filter on armour " + wrong.join(", ")).toStdString());

    // Back: each page as it was left.
    w.resize(1080, 480);
    w.show();
    w.chooseKind("Crafted Item");
    w.chooseSlot("Helmet");
    w.chooseStat("DEX");
    w.searchItems("evasion");
    const QStringList left = w.itemNames();
    const bool toSlots = w.goBack() && w.itemNames().isEmpty() && w.goBack() && !w.goBack();
    w.chooseKind("Crafted Item");
    w.chooseSlot("Helmet");
    check(toSlots && !left.isEmpty() && left.size() <= 12 && w.itemNames() == left, "New item: Back, and a slot opened again is as it was left");
    w.chooseSlot("Chest");
    check(w.itemNames().size() == 39, "New item: another slot starts with all its bases");
    w.chooseSlot("Weapon");
    w.chooseType("Bow");
    w.goBack();
    const bool types = w.itemNames().isEmpty() && w.chooseType("Wand") && w.itemNames().contains("Headless Cleric Wand");
    check(types && w.chooseType("Bow") && !w.itemNames().contains("Headless Cleric Wand") && w.itemNames().size() == 20, "New item: the weapon type changes from the bases and from Back");

    // Vorax Crafting.
    w.chooseKind("Vorax Crafting");
    QStringList limbs;
    for (const QString& limb : w.itemNames()) {
        w.chooseItem(limb);
        limbs << w.craftSlot();
        check(w.item()["craft"] == nlohmann::json{{"kind", "vorax"}, {"type", limb.toStdString()}}, ("New item: " + limb).toStdString());
    }
    check(limbs == QStringList{"Helmet", "Chest", "Gloves", "Boots", "Boots", "Belt", "Belt", "Amulet", "Ring", "Ring"}, "New item: the ten limbs and their slots");

    // Legendary: all but the slates, by slot; the search reads names and lines.
    QElapsedTimer clock;
    clock.start();
    w.show();
    w.chooseKind("Legendary");
    std::cout << "    New item: made in " << clock.elapsed() << " ms\n";
    QApplication::processEvents();
    const auto opened = clock.restart();
    const QStringList all = w.itemNames();
    int named = 0;
    for (const ItemTile* t : w.picker()->scroll()->findChildren<ItemTile*>()) named += !t->isHidden() && !t->caption().isEmpty() && t->caption() == t->accessibleName();
    check(named == all.size(), "New item: each legendary has its name under it");
    w.searchItems("tangle quantity");
    QApplication::processEvents();
    const auto searched = clock.restart();
    const bool byLine = w.itemNames().contains("Malign Embrace") && w.itemNames().size() < 60;
    w.searchItems("malign");
    const QStringList byName = w.itemNames();
    QApplication::processEvents();
    std::cout << "    New item: " << all.size() << " legendaries open in " << opened << " ms, the first search " << searched << " ms, the next " << clock.elapsed() << " ms\n";
    check(all.size() == 337 && !all.contains("Fallen Starlight") && byLine && byName == QStringList{"Malign Embrace"}, "New item: every legendary, and the search by name or affix");
    w.searchItems("");
    int sum = 0;
    wrong.clear();
    for (const QString& slot : w.slotNames()) {
        if (!w.chooseSlot(slot)) wrong << slot;
        sum += static_cast<int>(w.itemNames().size());
        // The Crafter must list it for the slot it opens with.
        for (const QString& name : w.itemNames().mid(0, 2)) {
            w.chooseItem(name);
            const auto made = CraftDialog(data, w.craftSlot(), w.item()).item();
            if (w.craftSlot() != want.at(slot).second || made["craft"]["legendary"].value("name", "") != name.toStdString()) wrong << name;
        }
    }
    check(wrong.isEmpty() && sum == 337 && !w.chooseStat("STR"), ("New item: the slots' legendaries, each opening in the Crafter " + wrong.join(", ")).toStdString());
    w.show();
    w.chooseSlot("Helmet");
    const auto helmets = w.itemNames().size();
    w.chooseStat("INT");
    const auto intHelmets = w.itemNames().size();
    w.chooseStat("");
    w.chooseSlot("");
    QApplication::processEvents();
    w.picker()->scroll()->verticalScrollBar()->setValue(300);
    w.goBack();
    w.chooseKind("Legendary");
    QApplication::processEvents();
    const int kept = w.picker()->scroll()->verticalScrollBar()->value();
    w.chooseItem(w.itemNames().value(200));   // and when the crafting window's Back shows it again
    const int at = w.picker()->scroll()->verticalScrollBar()->value();
    w.show();
    QApplication::processEvents();
    check(helmets == 39 && intHelmets == 13 && kept == 300 && at > 300 && w.picker()->scroll()->verticalScrollBar()->value() == at, "New item: a legendary slot's stat filter, and Back keeps the place");
    CraftDialog craft(data, w.craftSlot(), w.item());
    craft.addBack();
    for (QPushButton* b : craft.findChildren<QPushButton*>())
        if (b->text() == "Back") b->click();
    check(craft.result() == CraftDialog::kBack, "the crafting window's Back returns to New item");
    int lists = 0;
    for (const QComboBox* c : craft.findChildren<QComboBox*>()) lists += !c->isHidden() && c->findData("Malign Embrace") >= 0 ? 1 : 0;
    w.show();
    w.chooseSlot("Helmet");
    w.chooseItem("Malign Embrace");
    CraftDialog malign(data, w.craftSlot(), w.item());
    for (const QComboBox* c : malign.findChildren<QComboBox*>()) lists += !c->isHidden() && c->findData("Malign Embrace") >= 0 ? 1 : 0;
    check(lists == 0 && malign.item().value("name", "") == "Malign Embrace", "the crafting window has no list of legendaries");

    if (const char* shot = env("TOB_NEWITEM_SHOT")) {
        w.resize(1080, 720);
        const QFont font = QApplication::font();
        const auto save = [&](const char* name) {
            QApplication::processEvents();
            w.grab().save(QString("%1/%2.png").arg(shot, name));
        };
        const QString was = theme::current().id;
        const theme::Shape shape = theme::shape();
        if (const char* look = env("TOB_NEWITEM_THEME")) theme::apply(look, env("TOB_NEWITEM_SQUARE") ? theme::Shape::Square : theme::Shape::Soft);
        QApplication::setFont(QFont("Segoe UI", 9));
        NewItemWizard& page = w;
        page.goBack();
        save("1_kinds");
        page.chooseKind("Crafted Item");
        save("2_slots");
        page.chooseSlot("Helmet");
        save("3_helmets");
        page.chooseStat("DEX");
        save("3_helmets_dex");
        page.chooseSlot("Weapon");
        save("4_weapons");
        page.chooseType("Wand");
        save("5_wands");
        page.chooseKind("Vorax Crafting");
        save("6_vorax");
        page.chooseKind("Legendary");
        page.picker()->scroll()->verticalScrollBar()->setValue(0);
        save("7_legendaries");
        page.chooseSlot("Chest");
        save("8_chests");
        page.chooseSlot("");
        page.searchItems("spell burst");
        save("9_search");
        page.resize(860, 480);
        save("a_small_search");
        page.chooseKind("Crafted Item");
        save("b_small_slots");
        page.chooseSlot("Weapon");
        save("c_small_weapons");
        craft.resize(1280, 860);
        craft.show();
        QApplication::processEvents();
        craft.grab().save(QString("%1/d_crafting.png").arg(shot));
        craft.hide();
        QApplication::setFont(font);
        theme::apply(was, shape);
    }
}

void selftestGear(const Selftest& self) {
    checkNewItemWindow(self.data);
    checkBlendBoard(self.data);
    checkRandomRows(self.data);
    checkChangeBase(self.data);
    checkYougaParts(self);
    checkMythAndMiaParts(self);
    checkCraftedItems(self);
    checkInventoryMigration(self);
    checkNewItemEnergy(self.data);
    checkNewItemCardCloses(self.data);
    checkGraftTabs(self.data);
    checkGearTooltips(self);
    checkHoverDoesNotWait(self);
    checkCardOnlyCrafter(self);
    checkItemCards(self);
    checkPricelessLook(self.data);
    checkRollSlider();
    checkDefaultRoll(self.data);
    checkItemLevelBrackets(self.data);
    checkAffixTiers(self.data);
    checkPickRowHeights(self.data);
    checkTabsOnOpen(self.data, readJson(self.dataDir / "builds" / "Mia_Sage_2.json"));
    checkGearBatchDelete(self.data, readJson(self.dataDir / "builds" / "Mia_Sage_2.json"));
}
