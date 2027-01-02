// The Crafter self-check, area "import" (craft_selftest.h).
// Import from the game log: gear, talents, the hero and Hero Memories, Pactspirits, slates, skills.
#include "craft_selftest.h"

#include "CraftBoard.h"

#include "GameFolder.h"
#include "GameLog.h"
#include "HeroEditor.h"
#include "PactEditor.h"
#include "PriceCheck.h"
#include "PrismDialog.h"
#include "SlateEditor.h"
#include "TalentEditor.h"
#include "Theme.h"

#include "tob/Build.h"
#include "tob/Loadouts.h"
#include "tob/SkillDps.h"
#include "tob/Upgrades.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QTemporaryDir>

#include <cstdio>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <set>

namespace {

// tlidb lacks the owner's ring's T7 Critical Strike Rating; affix_tiers.json's (+(9–13)%) holds its 11.
void checkOwnerRingTier(const nlohmann::json& ring, const std::vector<std::string>& notes) {
    check(ring.is_object() && ring["suffixes"].size() == 1 && ring["suffixes"][0].value("tier", "") == "7" &&
              ring["suffixes"][0].value("values", nlohmann::json()) == nlohmann::json::array({11.0}) &&
              std::none_of(notes.begin(), notes.end(), [](const std::string& n) { return n.find("isn't in tlidb") != std::string::npos; }),
          "an affix tier tlidb lacks is read at affix_tiers.json's tier (the owner's ring T7, +11% Critical Strike Rating)");
}

// A log line without its roll is set to the top of its tier, with a note to check the item.
void checkRolllessImport(const CraftData& data, const nlohmann::json& ids) {
    const std::string rollless =
        "|   +equip+1+PageId [-1]\n"
        "|   |     | +Item+Level [100]\n"
        "|   |     | |    +BaseId [999]\n"
        "|   |     | |    +Prefix+1+Id [104700001]\n"
        "|   |     | |    +Suffix+1+Id [104700101]\n"
        "|   |     | |    |      | +DynArgs+1 [300.0]\n"
        "|   |     | +Index [1]\n";
    const auto topped = gamelog::importGear(gamelog::wornItems(rollless), data, ids);
    for (const auto& n : topped.empty() ? std::vector<std::string>() : topped[0].notes) std::cout << "    rollless note: " << n << "\n";
    check(topped.size() == 1 && topped[0].notes.size() == 1 &&
              topped[0].notes[0].find("no rolls for 1 value, set to the top of the tier") != std::string::npos,
          "a log line without its roll is set to the top of its tier, with a note to check the item");
}

// Issue #15 (owner, 2026-12-09): a False God's Skin can roll one option on several of its random lines ("+3 Dexterity per
// 4 level(s)" twice or more), so nothing in its lists is greyed, each line takes it and a saved copy opens with all of
// them. Pantheon's Elegy still greys a Dirge another line holds, in the muted colour (the theme's list colour hid it).
void checkRandomLineRepeats(const CraftData& data, const nlohmann::json& skin) {
    CraftDialog dialog(data, "Amulet", skin);
    const QString dex = "+3 Dexterity per 4 level(s)";
    const auto lists = dialog.findChildren<QListWidget*>("legendaryChoiceList");
    bool open = lists.size() == 4;
    for (QListWidget* l : lists) {
        for (int r = 0; r < l->count(); ++r) open = open && (l->item(r)->flags() & Qt::ItemIsEnabled);
        if (const auto at = l->findItems(dex, Qt::MatchExactly); !at.isEmpty()) l->setCurrentItem(at[0]);
        QApplication::processEvents();
    }
    const nlohmann::json made = dialog.item();
    const auto count = std::count_if(made["lines"].begin(), made["lines"].end(),
                                     [&](const nlohmann::json& l) { return l.is_string() && l.get<std::string>() == dex.toStdString(); });
    CraftDialog again(data, "Amulet", made);
    int kept = 0;
    for (QListWidget* l : again.findChildren<QListWidget*>("legendaryChoiceList"))
        if (l->currentItem() && l->currentItem()->text() == dex) ++kept;
    check(open && count == 4 && kept == 4,
          "False God's Skin can take +3 Dexterity per 4 level(s) on all four random lines, and keeps them when saved (" +
              std::to_string(count) + " in the item, " + std::to_string(kept) + " reopened)");
    // Chaotic Ending rolls one blessing affix on several of its three lines (owner, 2027-01-02).
    std::string slot;
    for (auto it = data.gearTypes.begin(); it != data.gearTypes.end(); ++it)
        for (const auto& slug : it->is_object() ? it->value("legendaries", nlohmann::json::array()) : nlohmann::json::array())
            if (slug == "Chaotic_Ending") slot = craftSlotForType(QString::fromStdString(it.key()), *it).toStdString();
    CraftDialog ending(data, QString::fromStdString(slot), {{"slot", slot}, {"name", "Chaotic Ending"}, {"craft", {{"kind", "legendary"}, {"legendary", {{"name", "Chaotic Ending"}}}}}});
    int free = 0;
    const auto blessings = ending.findChildren<PickList*>();
    for (PickList* list : blessings) {
        free += list->findChildren<PickRow*>().size() == 25;
        for (int r = 0; r < 25; ++r) free -= !list->row(r)->available();
        emit list->row(9)->clicked();
    }
    const nlohmann::json tripled = ending.item();
    const nlohmann::json reopened = CraftDialog(data, QString::fromStdString(slot), tripled).item();
    check(blessings.size() == 3 && free == 3 && std::count(tripled["lines"].begin(), tripled["lines"].end(), "+40% Blur Effect") == 3 && reopened["lines"] == tripled["lines"],
          "Chaotic Ending can take one blessing affix on all three random lines, and keeps them when saved");
    const nlohmann::json elegy = {{"slot", "Belt"}, {"name", "Pantheon's Elegy"},
                                  {"craft", {{"kind", "legendary"}, {"legendary", {{"name", "Pantheon's Elegy"}}}}}};
    CraftDialog belt(data, "Belt", elegy);
    QListWidget* gods = nullptr;
    QListWidget* lesser = nullptr;
    for (QListWidget* l : belt.findChildren<QListWidget*>("legendaryChoiceList"))
        (l->count() == 6 ? gods : lesser) = l;
    bool muted = false;
    if (gods && lesser && gods->currentItem())
        if (const auto same = lesser->findItems(gods->currentItem()->text(), Qt::MatchExactly); !same.isEmpty())
            if (const auto* rows = qobject_cast<const PickList*>(lesser->parentWidget())) muted = !rows->row(lesser->row(same[0]))->available() && rows->row(lesser->count() - 1)->available();
    check(muted, "Pantheon's Elegy shows a Dirge another line holds greyed, and the others not");
}

// Dawn Break's "Have Fervor" could not be corroded (a tester's screenshot, 2026-12-10): a legendary belt's Blending
// Ritual list, as wide as its longest ritual, made the page wider than the window, and each line's Corroded box, at the
// page's right, was out of sight. In Segoe UI, as the app; the self-check's own font can be a narrow one that fits.
void checkCorrodedBoxInSight(const CraftData& data) {
    const QFont was = QApplication::font();
    QApplication::setFont(QFont("Segoe UI", 9));
    {
        CraftDialog dialog(data, "Belt", {{"slot", "Belt"}, {"name", "Dawn Break"},
                                          {"craft", {{"kind", "legendary"}, {"corrosion", "desecration"},
                                                     {"legendary", {{"name", "Dawn Break"}}}}}});
        dialog.show();
        dialog.selectLegendaryLine(static_cast<int>(dialog.legendaryBoardLines().indexOf("Have Fervor")));
        QApplication::processEvents();
        QCheckBox* box = nullptr;
        for (QCheckBox* b : dialog.findChildren<QCheckBox*>())
            if (b->text() == "Corroded" && b->isVisible()) box = b;
        const bool inSight = box && box->visibleRegion().boundingRect() == box->rect();
        if (box) box->click();
        const nlohmann::json item = dialog.item();
        check(inSight, "a legendary belt's Corroded box is in sight in the Crafter's window (its right edge at " +
                           std::to_string(box ? box->mapTo(&dialog, QPoint(box->width(), 0)).x() : -1) + " of " +
                           std::to_string(dialog.width()) + ")");
        check(hasLine(item, "Have Fervor") && hasLine(item, "Immune to Trauma while Fervor is active"),
              "Dawn Break's Have Fervor corrodes: it stays and adds its Trauma line");
    }
    QApplication::setFont(was);
}

// Issue #9 (2026-12-03): a legendary whose card repeats one random line (False God's Skin's four "<Random stat buff
// affix>", tlidb) has that many lines in the Crafter, each with its list, starting on different options.
void checkRepeatedRandomLines(const CraftData& data) {
    const nlohmann::json skin = {{"slot", "Amulet"}, {"name", "False God's Skin"},
                                 {"craft", {{"kind", "legendary"}, {"legendary", {{"name", "False God's Skin"}}}}}};
    CraftDialog dialog(data, "Amulet", skin);
    const auto lists = dialog.findChildren<QListWidget*>("legendaryChoiceList");
    QSet<QString> picked;
    for (QListWidget* l : lists)
        if (l->currentItem()) picked.insert(l->currentItem()->text());
    const std::size_t lines = dialog.item()["lines"].size();   // +8 Strength, All Stats and the four random lines
    check(lists.size() == 4 && picked.size() == 4 && lines == 6,
          "False God's Skin has its four random stat buff lines in the Crafter, starting on four different options (" +
              std::to_string(lists.size()) + " lists, " + std::to_string(lines) + " lines)");
    checkRandomLineRepeats(data, skin);
}

// Phantom (owner's report, 2026-12-04): tlidb's page also shows Despised Shadow and Frantic Shadow (a Shadow Strike
// dagger) in cards with no header, and their lines were read as Phantom's. In game: +3 Intelligence, Max Mana, the Life
// Sealed level, the random aura, % Max Mana; nothing else.
void checkPhantom(const CraftData& data) {
    const nlohmann::json phantom = {{"slot", "Amulet"}, {"name", "Phantom"},
                                    {"craft", {{"kind", "legendary"}, {"legendary", {{"name", "Phantom"}}}}}};
    CraftDialog dialog(data, "Amulet", phantom);
    const QStringList board = dialog.legendaryBoardLines();
    const std::string lines = dialog.item()["lines"].dump();
    std::cout << "    Phantom: " << board.join(" / ").toStdString() << "\n";
    check(board.size() == 5 && board[0].contains("Intelligence") && board[1].contains("Max Mana") &&
              board[2].contains("Life Sealed") && board[3].contains("when at Full Mana") && board[4].contains("% Max Mana") &&
              lines.find("Shadow") == std::string::npos && lines.find("gear") == std::string::npos,
          "Phantom has its own four lines and +3 Intelligence, none of Despised or Frantic Shadow's");
    // The board is built more than once while the Crafter opens; only the last "Legendary affix" heading shows (the
    // owner's screenshot had an old one over the lines).
    dialog.resize(1000, 900);
    dialog.show();
    for (int k = 0; k < 3; ++k) QApplication::processEvents();
    int headings = 0;
    for (const QLabel* l : dialog.findChildren<QLabel*>())
        if (l->text() == "Legendary affix" && l->isVisible()) ++headings;
    check(headings == 1, "the Crafter shows one Legendary affix heading (" + std::to_string(headings) + ")");
    if (const char* shot = env("TOB_PHANTOM_SHOT")) dialog.grab().save(shot);   // dev: the Crafter on Phantom
    dialog.hide();
}

// Omniscient Prototype (SS14) on Divine Body (base 3299), an INT Chest Armor no type page lists (owner's
// report, 2026-12-03): it imports, and its gear type is found for the Crafter.
void checkOmniscientPrototypeImport(const CraftData& data) {
    const std::string protoLog =
        "|   +wearItems+1+PageId [-1]\n"
        "|   |         | +Item+BaseId [3299]\n"
        "|   |         | |    +UniqueItmId [112145]\n"
        "|   |         | |    +Prefix+1+Id [51414511]\n"
        "|   |         | |    |      | +DynArgs+1 [7.0]\n"
        "|   |         | |    |      +2+Id [51414521]\n"
        "|   |         | |    |      +3+Id [51414531]\n"
        "|   |         | |    |      +4+Id [51414541]\n"
        "|   |         | +Index [4]\n";
    const auto proto = gamelog::importGear(gamelog::wornItems(protoLog), data, data.itemIds);
    for (const auto& n : proto.empty() ? std::vector<std::string>() : proto[0].notes) std::cout << "    prototype note: " << n << "\n";
    check(proto.size() == 1 && proto[0].slot == "Chest" && proto[0].craft.is_object() && proto[0].notes.empty() &&
              proto[0].craft["legendary"].value("name", "") == "Omniscient Prototype",
          "Omniscient Prototype imports from the game log into the Chest slot");
    if (proto.size() == 1 && proto[0].craft.is_object()) {
        nlohmann::json protoBuild = nlohmann::json::object();
        GearEditor protoTab(data);
        protoTab.setBuild(&protoBuild);
        protoTab.importItems({{proto[0].slot, proto[0].craft}}, {0});
        std::cout << "    prototype item: " << protoBuild["items"].dump() << "\n";
        const nlohmann::json protoLines = protoBuild["items"].empty() ? nlohmann::json::array() : protoBuild["items"][0]["lines"];
        check(std::find(protoLines.begin(), protoLines.end(), "+7 Gear Armor") != protoLines.end() &&
                  std::find(protoLines.begin(), protoLines.end(), "Almighty") != protoLines.end(),
              "an imported Omniscient Prototype keeps its rolled Gear Armor and Almighty");
        CraftDialog protoDialog(data, "Chest", protoBuild["items"].empty() ? nlohmann::json::object() : protoBuild["items"][0]);
        const nlohmann::json reopened = protoDialog.item();
        check(protoDialog.gearTypeName() == "INT Chest Armor" && reopened.value("name", "") == "Omniscient Prototype",
              "the Crafter opens an imported Omniscient Prototype as an INT Chest Armor");
    }
}

// Unholy Prayer rolls one Blessing's pair with its own resistance (owner, 2026-11-09): its Focus lines' ids name the
// legendary and pick the Focus pair, once.
// Pantheon's Elegy (owner, 2026-11-11): one Six Gods Dirge and two Six Gods and Lesser Deities Dirges, each
// picked from a list beside its line; a Dirge on one line is greyed on the others. A Corroded Dirge shows its
// extra line (the Corroded list pairs them).
void checkPantheonsElegy(const CraftData& data) {
    const nlohmann::json elegy = {{"slot", "Belt"}, {"name", "Pantheon's Elegy"},
                                  {"craft", {{"kind", "legendary"}, {"legendary", {{"name", "Pantheon's Elegy"}}}}}};
    CraftDialog dialog(data, "Belt", elegy);
    // The six Gods' list, then the two lists with the Lesser Deities too.
    QListWidget* gods = nullptr;
    std::vector<QListWidget*> lesser;
    for (QListWidget* l : dialog.findChildren<QListWidget*>("legendaryChoiceList"))
        if (l->count() == 6) gods = l;
        else if (l->count() == 24) lesser.push_back(l);
    const nlohmann::json made = dialog.item();
    QStringList dirges;
    for (const auto& l : made["lines"])
        if (QString::fromStdString(l.get<std::string>()).endsWith("'s Dirge")) dirges << QString::fromStdString(l.get<std::string>());
    const bool three = gods && lesser.size() == 2 && dirges.size() == 3 &&
                       QSet<QString>(dirges.begin(), dirges.end()).size() == 3;
    // The game's order: the Six Gods Dirge first, then the two Lesser Deities ones (owner, 2026-11-11).
    const QStringList board = dialog.legendaryBoardLines();
    check(gods && gods->currentItem() && board.size() == 7 && board[4] == gods->currentItem()->text() &&
              dirges.size() == 3 && dirges[0] == board[4],
          "Pantheon's Elegy's lines in the game's order: the Six Gods Dirge, then the two Lesser Deities Dirges");
    bool greyed = false, picked = false;
    if (gods && lesser.size() == 2) {
        const QString held = gods->currentItem() ? gods->currentItem()->text() : QString();
        const auto same = lesser[0]->findItems(held, Qt::MatchExactly);
        greyed = !same.isEmpty() && !(same[0]->flags() & Qt::ItemIsEnabled);
        lesser[0]->setCurrentRow(lesser[0]->count() - 1);   // Alchemist's Dirge
        QApplication::processEvents();
        picked = dialog.item()["lines"].dump().find("Alchemist's Dirge") != std::string::npos &&
                 !(lesser[1]->item(lesser[1]->count() - 1)->flags() & Qt::ItemIsEnabled);
    }
    check(three && greyed && picked,
          "Pantheon's Elegy shows three Dirge lines, each with its list; a Dirge on one line is greyed on the others");
    nlohmann::json corroded = elegy;
    corroded["craft"]["corrosion"] = "arrogance";
    corroded["craft"]["legendary"]["choices"] = {
        {{"group", "<Random Dirge of the Six Gods>"}, {"index", 3}, {"corroded", true}, {"values", {20}}}};
    CraftDialog war(data, "Belt", corroded);
    const std::string lines = war.item()["lines"].dump();
    check(lines.find("God of War's Dirge") != std::string::npos &&
              lines.find("+20% additional damage on Critical Strike") != std::string::npos,
          "a Corroded Dirge comes with its extra line (God of War's: +20% additional damage on Critical Strike)");
    if (const char* shot = env("TOB_ELEGY_SHOT")) {   // dev: the Crafter on the second Dirge line
        dialog.selectLegendaryLine(5);
        dialog.resize(1000, 900);
        dialog.show();
        for (int k = 0; k < 3; ++k) QApplication::processEvents();
        dialog.grab().save(shot);
    }
}

// Random lines under one heading that roll from lists of their own (issue #73): Verdant Steps' three, Throat-Slasher's two.
void checkListsUnderOneHeading(const CraftData& data) {
    const auto counts = [&](const char* slot, const char* name) {
        const nlohmann::json item = {{"slot", slot}, {"name", name}, {"craft", {{"kind", "legendary"}, {"legendary", {{"name", name}}}}}};
        CraftDialog dialog(data, slot, item);
        std::vector<int> out;
        for (QListWidget* l : dialog.findChildren<QListWidget*>("legendaryChoiceList")) out.push_back(l->count());
        std::ranges::sort(out);
        bool numbered = false;
        for (const QLabel* l : dialog.findChildren<QLabel*>()) numbered = numbered || l->text().endsWith("Affix 2");
        const std::string lines = dialog.item()["lines"].dump();
        return std::tuple(out, numbered, lines);
    };
    const auto [verdant, numbered, lines] = counts("Boots", "Verdant Steps");
    check(verdant == std::vector<int>{2, 3, 5} && !numbered && lines.find("additional Physical Damage for you and your Minions") != std::string::npos &&
              std::get<0>(counts("Main Hand", "Throat-Slasher")) == std::vector<int>{2, 2},
          "Verdant Steps' three random lines and Throat-Slasher's two each roll from their own list");
}

// A random affix of two lines is one option, normal and corroded (a player's Imperial Iron Sentry, 2026-12-26), and an item
// saved when each of its lines counted as an option opens on the same affix.
void checkTwoLineRandom(const CraftData& data) {
    const std::string group = "<A Random Attack Sentry or Spell Sentry Affix>";
    const auto linesWith = [&](const nlohmann::json& choice, const char* corrosion) {
        CraftDialog dialog(data, "Helmet", {{"slot", "Helmet"}, {"name", "Imperial Iron Sentry"},
                                            {"craft", {{"kind", "legendary"}, {"corrosion", corrosion},
                                                       {"legendary", {{"name", "Imperial Iron Sentry"}, {"choices", {choice}}}}}}});
        QListWidget* list = dialog.findChild<QListWidget*>("legendaryChoiceList");
        check(list && list->count() == 2, "Imperial Iron Sentry's random line offers its two affixes");
        const nlohmann::json item = dialog.item();
        CraftDialog again(data, "Helmet", item);
        check(again.item()["lines"] == item["lines"], "and opens again as it was saved");
        return item["lines"];
    };
    const auto has = [](const nlohmann::json& lines, const char* line) { return std::find(lines.begin(), lines.end(), line) != lines.end(); };
    const nlohmann::json strike = linesWith({{"group", group}, {"index", 0}, {"corroded", true}, {"values", {101}}}, "arrogance");
    check(has(strike, "Sentries can perform Multistrike") &&
              has(strike, "+101% additional damage for deployed Sentries when they Multistrike"),
          "corroded, its Multistrike affix has both lines, at +101%");
    // Old saves: 1 was Multistrike's second line, 2 and 3 Spell Burst's two.
    const nlohmann::json oldStrike = linesWith({{"group", group}, {"index", 1}, {"corroded", false}, {"values", {65}}}, "none");
    const nlohmann::json oldBurst = linesWith({{"group", group}, {"index", 2}, {"corroded", false}, {"values", nlohmann::json::array()}}, "none");
    check(has(oldStrike, "Sentries can perform Multistrike") &&
              has(oldStrike, "+65% additional damage for deployed Sentries when they Multistrike") &&
              has(oldBurst, "Sentries can activate Spell Burst"),
          "one saved before opens on the affix its line belongs to");
}

// Lower tiers of legendary lines (legendary_tiers.json): Iris's Lv. 35 Interlocking Soul rolled +82% Minion Damage,
// inside tier 2's 60-90 (owner, 2026-11-07), and a tier 2 Cry of Divinity gives 4 Command (owner, 2026-11-04).
void checkLegendaryTiers(const CraftData& data, const nlohmann::json& ids) {
    const nlohmann::json* soul = data.legendaries.contains("Interlocking Soul") ? &data.legendaries["Interlocking Soul"] : nullptr;
    check(soul && (*soul)["lines"][1].value("lower", nlohmann::json::array()) == nlohmann::json::array({"+(60–90)% Minion Damage"}),
          "Interlocking Soul's Minion Damage line has its tier 2, +(60–90)%");
    // The game log's tier digit 2 picks it, with its roll.
    const std::string log =
        "|   +equip+2+PageId [-1]\n"
        "|   |     | +Item+UniqueItmId [110607]\n"
        "|   |     | |    +Prefix+1+DynArgs+1 [82.0]\n"
        "|   |     | |    |      | +Id [51260722]\n"
        "|   |     | +Index [2]\n";
    const auto imported = gamelog::importGear(gamelog::wornItems(log), data, ids);
    const nlohmann::json legendary = imported.size() == 1 ? imported[0].craft.value("legendary", nlohmann::json::object()) : nlohmann::json::object();
    const nlohmann::json line = legendary.value("lines", nlohmann::json::array()).size() > 1 ? legendary["lines"][1] : nlohmann::json();
    check(line.is_object() && line.value("tier", 1) == 2 && line.value("values", nlohmann::json()) == nlohmann::json::array({82.0}),
          "a game-log tier 2 Interlocking Soul line is tier 2 with its +82%");
    CraftDialog soulDialog(data, "Main Hand", {{"slot", "Main Hand"}, {"name", "Interlocking Soul"},
                                               {"craft", {{"kind", "legendary"}, {"legendary", legendary}}}});
    const nlohmann::json soulItem = soulDialog.item();
    check(hasLine(soulItem, "+82% Minion Damage") &&
              soulItem["craft"]["legendary"]["lines"][1].value("tier", 1) == 2,
          "the Crafter shows the tier 2 line (+82% Minion Damage) and saves its tier");
    // Cry of Divinity's tier 2 (its third line); a corroded line is the corroded one whatever tier was saved.
    nlohmann::json cry = {{"kind", "legendary"}, {"corrosion", "arrogance"},
                          {"legendary", {{"name", "Cry of Divinity"},
                                         {"lines", {{{"corroded", false}, {"values", nlohmann::json::array()}},
                                                    {{"corroded", false}, {"values", nlohmann::json::array()}},
                                                    {{"corroded", false}, {"tier", 2}, {"values", nlohmann::json::array()}}}}}}};
    check(hasLine(craft(data, "Belt", cry), "Gains 4 Command every second for 2 s when Minions land a Critical Strike"),
          "a tier 2 Cry of Divinity gains 4 Command for 2 s");
    cry["legendary"]["lines"][2]["corroded"] = true;
    check(hasLine(craft(data, "Belt", cry), "Gains 12 Command every second for 4 s when Minions land a Critical Strike"),
          "a corroded line is the corroded one, whatever tier was saved");
}

// First Aember's Mutations keep the base affixes and add an Aember Base each, up to 4 (tlidb), the same base again
// included (reported by the tli-toolkit dev, 2026-12-07: a repeated pick overwrote the earlier one). Every base the log
// gives is kept, and the Crafter shows them with the implicit still there.
void checkFirstAemberMutations(const CraftData& data) {
    const std::string log =
        "|   +equip+9+PageId [-1]\n"
        "|   |     | +Item+UniqueItmId [112358]\n"
        "|   |     | |    +Prefix+1+Id [51435821]\n"
        "|   |     | |    +BaseAffix+1+Id [1500114]\n"
        "|   |     | |    |         +2+Id [1500114]\n"
        "|   |     | |    |         +3+Id [60064009]\n"
        "|   |     | |    |         | +DynArgs+1 [18.0]\n"
        "|   |     | +Index [9]\n";
    const auto imported = gamelog::importGear(gamelog::wornItems(log), data, data.itemIds);
    for (const auto& n : imported.empty() ? std::vector<std::string>() : imported[0].notes) std::cout << "    aember note: " << n << "\n";
    const nlohmann::json craft = imported.size() == 1 ? imported[0].craft : nlohmann::json::object();
    const nlohmann::json bases = craft.value("legendary", nlohmann::json::object()).value("aember", nlohmann::json::array());
    check(imported.size() == 1 && imported[0].notes.empty() && craft.value("corrosion", "") == "aember" && bases.size() == 3 &&
              bases[0].value("text", "") == "+1 to Max Tenacity Blessing Stacks" && bases[1] == bases[0] &&
              bases[2].value("values", nlohmann::json()) == nlohmann::json::array({18.0}),
          "a game-log First Aember keeps every Mutation base, a repeated pick included");
    CraftDialog dialog(data, "Gloves", {{"slot", "Gloves"}, {"name", "First Aember"}, {"craft", craft}});
    const nlohmann::json item = dialog.item();
    const std::string lines = item["lines"].dump();
    std::size_t tenacity = 0;
    for (const auto& l : item["lines"]) tenacity += l.get<std::string>() == "+1 to Max Tenacity Blessing Stacks";
    check(item["craft"].value("corrosion", "") == "aember" && item["craft"]["legendary"]["aember"].size() == 3 && tenacity == 2 &&
              lines.find("+18% chance to Mark the target on hit") != std::string::npos &&
              lines.find("+1777 Gear Armor") != std::string::npos,
          "the Crafter's First Aember holds its three Aember Bases and keeps its implicit");
}

// A Law of Greed has one of its three Max Spell Burst lines (owner, 2026-12-23, issue #45), third on the item: in the
// Crafter, from the game log, and one saved with all three. A Vorax limb can still graft any of them.
void checkLawOfGreed(const CraftData& data, const nlohmann::json& ids) {
    auto lines = [&data](const nlohmann::json& legendary) {
        const nlohmann::json item = {{"slot", "Amulet"}, {"name", "Law of Greed"}, {"craft", {{"kind", "legendary"}, {"legendary", legendary}}}};
        CraftDialog dialog(data, "Amulet", item);
        return dialog.item()["lines"];
    };
    auto burst = [](const nlohmann::json& all) {
        int n = 0;
        for (const auto& l : all) n += l.get<std::string>().find("per stack of Max Spell Burst") != std::string::npos ? 1 : 0;
        return n;
    };
    nlohmann::json saved = {{"name", "Law of Greed"}, {"lines", nlohmann::json::array()}};   // issue #45's item
    for (const auto& v : {std::vector<double>{30}, {27}, {80}, {60}, {60}, {}}) saved["lines"].push_back({{"corroded", false}, {"values", v}});
    const nlohmann::json older = lines(saved);
    check(older.size() == 5 && burst(older) == 1 && older[1] == "+30% Max Life, Max Mana, and Max Energy Shield" &&
              older[2] == "+27% chance to avoid Elemental Ailments" && older[3].get<std::string>().find("% damage per stack") != std::string::npos &&
              older[4].get<std::string>().starts_with("Seals 10% Max Mana"),
          "a Law of Greed saved with all three Max Spell Burst lines keeps one, and its other rolls");
    const std::string log =
        "|   +equip+6+PageId [-1]\n"
        "|   |     | +Item+UniqueItmId [113284]\n"
        "|   |     | |    +Prefix+1+DynArgs+1 [55.0]\n"
        "|   |     | |    |      | +Id [51528441]\n"
        "|   |     | +Index [6]\n";
    const auto worn = gamelog::importGear(gamelog::wornItems(log), data, ids);
    const nlohmann::json kept = worn.size() == 1 ? worn[0].craft.value("legendary", nlohmann::json::object()) : nlohmann::json::object();
    const nlohmann::json imported = lines(kept);
    check(worn.size() == 1 && worn[0].notes.empty() && burst(imported) == 1 &&
              imported.dump().find("+55% Skill Area per stack of Max Spell Burst, up to +240%") != std::string::npos,
          "a game-log Law of Greed has the one it rolled (Skill Area)");
    const nlohmann::json line = {{"at", 1}, {"corroded", false}, {"side", "suffix"}, {"values", {47.0}},
                                 {"text", "+(40–50)% Projectile Speed per stack of Max Spell Burst, up to +200%"}};
    const nlohmann::json limb = {{"slot", "Amulet"}, {"name", "Vorax Limb: Neck"},
                                 {"craft", {{"kind", "vorax"}, {"type", "Vorax Limb: Neck"}, {"ilvl", 82},
                                            {"organ", {{"legendary", "Law of Greed"}, {"lines", nlohmann::json::array({line})}}}}}};
    CraftDialog graft(data, "Amulet", limb);
    int offered = 0;
    bool corrodes = false;
    for (const QComboBox* box : graft.findChildren<QComboBox*>()) {
        int here = 0;
        for (int i = 0; i < box->count(); ++i) here += box->itemData(i).toString().contains("per stack of Max Spell Burst") ? 1 : 0;
        offered = std::max(offered, here);
        corrodes = corrodes || (here == 3 && box->count() == 7);   // "(None)" and the six lines
    }
    check(offered == 3 && corrodes && graft.item()["lines"].dump().find("+47% Projectile Speed per stack") != std::string::npos,
          "a Vorax limb can graft any of Law of Greed's lines, and keeps the one it has");
}

// A Vorax ring with rolled lines of a legendary grafted on: Verdant Steps' have an id only in item_ids.json (a player's
// report, 2026-12-31: the board offered its fixed line alone), Law of Greed's in legendaries.json.
void checkRolledGraftImport(const CraftData& data) {
    const auto grafted = [&](const char* base, const char* slot, const char* id, const char* roll) {
        const std::string log = std::string("|   +equip+") + slot + "+PageId [-1]\n|   |     | +Item+BaseId [" + base +
                                "]\n|   |     | |    +Level [100]\n|   |     | |    +Prefix+1+DynArgs+1 [" + roll +
                                "]\n|   |     | |    |      | +Id [" + id + "]\n|   |     | +Index [" + slot + "]\n";
        const auto items = gamelog::importGear(gamelog::wornItems(log), data, data.itemIds);
        for (const auto& i : items)
            for (const auto& n : i.notes) std::cout << "    graft note: " << n << "\n";
        return items.size() == 1 && items[0].craft.is_object() ? items[0].craft.value("organ", nlohmann::json::object()) : nlohmann::json::object();
    };
    const auto is = [](const nlohmann::json& organ, const std::string& legendary, const std::string& text, double roll) {
        return organ.value("legendary", "") == legendary && organ["lines"].size() == 1 && organ["lines"][0].value("text", "") == text &&
               organ["lines"][0]["values"] == nlohmann::json::array({roll});
    };
    check(is(grafted("380009", "6", "51443971", "7.0"), "Verdant Steps",
             "Origin of Thunder gains an additional effect: +(6–8)% additional Lightning Damage for you and your Minions", 7.0),
          "a game-log Vorax ring keeps the rolled Verdant Steps line grafted on it");
    const nlohmann::json corroded = grafted("380009", "6", "51443970", "11.0");
    check(corroded.contains("lines") && corroded["lines"][0].value("corroded", false) && corroded["lines"][0]["values"] == nlohmann::json::array({11.0}),
          "... and its corroded version");
    std::string neck;
    for (const auto& [id, b] : data.itemIds["bases"].items())
        if (b.value("type", "") == "Vorax Limb: Neck") neck = id;
    check(is(grafted(neck.c_str(), "5", "51528441", "55.0"), "Law of Greed",
             "+(40–60)% Skill Area per stack of Max Spell Burst, up to +240%", 55.0),
          "a game-log Vorax neck keeps the Law of Greed line it has, not its first one");
}

void checkPrayerImport(const CraftData& data, const nlohmann::json& ids) {
    const std::string prayer =
        "|   +equip+2+PageId [-1]\n"
        "|   |     | +Item+UniqueItmId [777]\n"
        "|   |     | |    +Prefix+1+Id [54526581]\n"
        "|   |     | |    +Prefix+2+Id [54526591]\n"
        "|   |     | +Index [2]\n";
    const auto prayed = gamelog::importGear(gamelog::wornItems(prayer), data, ids);
    for (const auto& n : prayed.empty() ? std::vector<std::string>() : prayed[0].notes) std::cout << "    prayer note: " << n << "\n";
    const nlohmann::json prayerChoices =
        prayed.size() == 1 ? prayed[0].craft.value("legendary", nlohmann::json::object()).value("choices", nlohmann::json::array())
                           : nlohmann::json::array();
    check(prayed.size() == 1 && prayed[0].notes.empty() && prayerChoices.size() == 1 &&
              prayerChoices[0].value("group", "") == "<Random Blessing>" && prayerChoices[0].value("index", -1) == 1,
          "a game-log Unholy Prayer is its one Blessing pair (Focus)");
    // Oathkeeper rolls one element's line (owner, 2026-11-24): the log's Lightning one, with its rolls, and no other element.
    const std::string sword =
        "|   +equip+2+PageId [-1]\n"
        "|   |     | +Item+UniqueItmId [110409]\n"
        "|   |     | |    +Prefix+1+DynArgs+1 [4.0]\n"
        "|   |     | |    |      | |       +2 [57.0]\n"
        "|   |     | |    |      | +Id [51240931]\n"
        "|   |     | |    |      +2+DynArgs+1 [11.0]\n"
        "|   |     | |    |      | +Id [51240941]\n"
        "|   |     | +Index [2]\n";
    const auto oath = gamelog::importGear(gamelog::wornItems(sword), data, ids);
    const nlohmann::json kept = oath.size() == 1 ? oath[0].craft.value("legendary", nlohmann::json::object()) : nlohmann::json::object();
    check(kept.value("choices", nlohmann::json::array()).size() == 1 && kept["choices"][0].value("index", -1) == 2 &&
              kept["choices"][0]["values"] == nlohmann::json::array({4.0, 57.0}) &&
              kept.value("lines", nlohmann::json::array()).size() == 4,
          "a game-log Oathkeeper has its one element's line (Lightning, 4 - 57)");
    CraftDialog oathDialog(data, "Main Hand", {{"slot", "Main Hand"}, {"name", "Oathkeeper"},
                                               {"craft", {{"kind", "legendary"}, {"legendary", kept}}}});
    const std::string oathLines = oathDialog.item()["lines"].dump();
    check(oathLines.find("Adds 4 - 57 Lightning Damage to the gear") != std::string::npos &&
              oathLines.find("Fire Damage to the gear") == std::string::npos && oathLines.find("Cold Damage to the gear") == std::string::npos,
          "the Crafter's Oathkeeper has one element's line");
    // One saved with all three elements (before 2026-11-24): its other lines keep their rolls.
    nlohmann::json older = {{"name", "Oathkeeper"}, {"lines", nlohmann::json::array()}};
    for (const auto& v : {std::vector<double>{26, 36}, {28, 34}, {4, 57}, {12}, {}, {}, {}})
        older["lines"].push_back({{"corroded", false}, {"values", v}});
    CraftDialog olderDialog(data, "Main Hand", {{"slot", "Main Hand"}, {"name", "Oathkeeper"},
                                                {"craft", {{"kind", "legendary"}, {"legendary", older}}}});
    check(olderDialog.item()["lines"].dump().find("+12% gear Attack Speed") != std::string::npos,
          "an Oathkeeper saved with all three elements keeps its other rolls");
    // Folklore of Locking Fingers has one ring-slot line, the left's or the right's (owner, 2026-12-05). One saved with
    // both (before then) gets the left's, third on the item, and keeps the lines around it.
    nlohmann::json folklore = {{"name", "Folklore of Locking Fingers"}, {"lines", nlohmann::json::array()}};
    for (int i = 0; i < 5; ++i) folklore["lines"].push_back({{"corroded", false}, {"values", nlohmann::json::array()}});
    CraftDialog folkloreDialog(data, "Ring 2", {{"slot", "Ring 2"}, {"name", "Folklore of Locking Fingers"},
                                                {"craft", {{"kind", "legendary"}, {"legendary", folklore}}}});
    const nlohmann::json folkloreLines = folkloreDialog.item()["lines"];
    check(folkloreLines.dump().find("left Ring slot") != std::string::npos &&
              folkloreLines.dump().find("right Ring slot") == std::string::npos && folkloreLines.size() == 5 &&
              folkloreLines[3].get<std::string>().find("left Ring slot") != std::string::npos &&
              folkloreLines[4].get<std::string>().find("+2% Damage Over Time") != std::string::npos,
          "the Crafter's Folklore of Locking Fingers has one ring-slot line, third");
    checkLawOfGreed(data, ids);
    checkPantheonsElegy(data);
    checkListsUnderOneHeading(data);
    checkRepeatedRandomLines(data);
    checkCorrodedBoxInSight(data);
    checkPhantom(data);
    checkOmniscientPrototypeImport(data);   // a legendary on a base no type page lists
    checkLegendaryTiers(data, ids);
    checkTwoLineRandom(data);
    checkFirstAemberMutations(data);
}

// Core talent mutations: a replacement prism replaces the core talent; with its mutation in slot 3 it adds on, once
// (owner). Effortless Command's three are listed by tlidb with a bare id for their effect (issue #27).
void checkCoreMutations(const nlohmann::json& prisms) {
    const std::string ripple = "Replaces the Core Talent on the God of Might/Goddess of Hunting/Goddess of Knowledge/God of War/"
                               "Goddess of Deception/God of Machines Advanced Talent Panel with Spell Ripple";
    std::string mutation;
    for (const auto& s : prisms["slot3"])
        if (s.value("text", "").find("[Spell Ripple]") != std::string::npos) mutation = s.value("text", "");
    const nlohmann::json plain = PrismDialog(prisms, {{"rarity", "legendary"}, {"base_text", ripple}}).prism();
    const nlohmann::json mutated =
        PrismDialog(prisms, {{"rarity", "legendary"}, {"base_text", ripple}, {"slot3_text", mutation}}).prism();
    check(plain.contains("core_replace") && !plain.contains("core_add") && !mutated.contains("core_replace") &&
              mutated.value("core_add", nlohmann::json::array()).size() == 1,
          "Spell Ripple replaces the core talent, and with its mutation adds to it once");
    const std::string effortless = ripple.substr(0, ripple.rfind("Spell Ripple")) + "Effortless Command";
    const std::string gains = " | Mutated Core Talents no longer replace the original talent, but add the following to the "
                              "Core Talent in the current Talent Panel: ";
    int added = 0, restored = 0;
    for (const char* penalty : {"-5% Elemental Resistance", "-30 to All Stats", "-8% Defense"})
        for (const char* effect : {"[Effortless Command] +1000 Max Energy", "1204411023"}) {
            const nlohmann::json p = PrismDialog(prisms, {{"rarity", "legendary"}, {"base_text", effortless},
                                                          {"slot3_text", penalty + gains + effect}}).prism();
            const bool good = !p.contains("core_replace") && p.value("core_add", nlohmann::json()) == nlohmann::json{"+1000 Max Energy"} &&
                              p.value("slot3", "") == penalty + gains + "[Effortless Command] +1000 Max Energy";
            (effect[0] == '[' ? added : restored) += good;
        }
    check(added == 3, "each Effortless Command mutation adds 1000 Max Energy to the page's core talent");
    check(restored == 3, "a prism saved with the mutation's bare id opens as Effortless Command's");
}

// A game-log page with a replacement core prism and no core id the board knows (owner, 2026-12-05, issue #11): the
// replacement is selected once the page has a core talent's points (24), and left for the player to pick below that.
void checkReplacementCoreImport(std::string log, const std::function<gamelog::Character(const std::string&)>& import) {
    log.erase(log.find("|           |    | +bonusGeniusInfo"), log.find("+playerData") - log.find("|           |    | +bonusGeniusInfo"));
    auto core = [&](const std::string& l) {
        const gamelog::Character c = import(l);
        return c.talents.is_array() && c.talents.size() == 1 ? c.talents[0].value("core", nlohmann::json::array()) : nlohmann::json();
    };
    check(core(log).empty(), "a replacement core prism on a page under 24 points leaves the core for the player to pick");
    std::string full = log;
    full.replace(full.find("+point [3]"), 10, "+point [24]");
    check(core(full) == nlohmann::json::array({"Unmatched Valor"}),
          "a replacement core prism on a page with 24 points is selected on import");
}

// A canvas support's tier whose cell joins two lines with " | " (Forking Thunder: Swift Bolt): picking T0 replaces the
// card's T1 lines, and the damage line is there once (Killer_Sage_forking, 2026-11-11, had both T1's and T0's).
void checkCanvasTierLines(const nlohmann::json& skillJson) {
    const std::vector<std::string> lines = canvasLines(skillJson["Forking Thunder: Swift Bolt (Magnificent)"], "0");
    const auto count = [&](const std::string& part) {
        return std::count_if(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(part) != std::string::npos; });
    };
    check(count("additional damage for the supported skill for each time") == 1 && count("(4.0") == 1 &&
              count("additional Projectile Speed") == 1,
          "a canvas support's tier of two joined lines replaces the card's lines, each once");
}

// A game-log Inverse Image: its slot, tempered effects and reflected talents; its affixes by family, whatever the tier
// digit (Killer_Sage_forking, 2026-11-11: its Medium 63% came in under another id than the owner's).
// A gem's level comes from its detail record, joined on the full instance id. A record under another instance id (the
// TLI Toolkit dev's synthetic log, 2026-12-04) leaves the level unknown, as a log that cut it off does: the import sets
// 20, notes it and marks it "level_guessed", which the engine reports in BuildState::filled. The matching id reads it.
void checkCutOffLevels(const std::function<gamelog::Character(const std::string&)>& import) {
    auto log = [](const std::string& detailId) {
        return "ItemChange@ Add Id=7065_main BagNum=1 in PageId=-6 SlotId=1\n"
               "ItemChange@ Add Id=7469_support BagNum=1 in PageId=-6 SlotId=101\n"
               "+Item+BaseId [7065]\n     +Id [" + detailId + "]\n     +Level [2]\n"
               "+Item+BaseId [7469]\n     +Id [7469_support]\n     +Level [1]\n";
    };
    const gamelog::Character other = import(log("7065_other")), matched = import(log("7065_main"));
    const nlohmann::json lances = other.skills["active"][0], support = lances["supports"][0];
    bool noted = false;
    for (const auto& n : other.skillNotes) noted = noted || n.find("set to 20: Ice Lances") != std::string::npos;
    check(lances.value("name", "") == "Ice Lances" && !lances.contains("level") && lances.value("level_guessed", false) && noted &&
              support.value("name", "") == "Wind Projectiles" && support.value("level", 0) == 1 && !support.contains("level_guessed"),
          "a gem whose level record is under another instance id is set to 20, noted and marked level_guessed");
    const nlohmann::json read = matched.skills["active"][0];
    check(read.value("level", 0) == 2 && !read.contains("level_guessed"), "the same log with the matching instance id reads level 2, unmarked");
}

// Still Attack has no Cooldown or Duration bonus: the import sets, flags and notes none (owner, 2026-12-04).
void checkMediumWithoutBonus(const std::function<gamelog::Character(const std::string&)>& import) {
    const gamelog::Character still = import(
        "ItemChange@ Add Id=7143_aa BagNum=1 in PageId=-6 SlotId=1\n"
        "ItemChange@ Add Id=8019_dd BagNum=1 in PageId=-6 SlotId=101\n"
        "+dressSkillItems+1+Item+Level [20]\n"
        "|               | |    +BaseId [8019]\n"
        "|               | |    +Id [8019_dd]\n"
        "|               | |    +Prefix+1+Id [771019000]\n"
        "|               | |    |      | +DynArgs+1 [25.0]\n"
        "|               | |    |      +2+Id [771019010]\n");
    const nlohmann::json entry = still.skills.is_object() ? still.skills["active"][0]["supports"][0] : nlohmann::json();
    bool asked = false;
    for (const auto& n : still.skillNotes) asked = asked || (n.find("Still Attack") != std::string::npos && n.find("Duration") != std::string::npos);
    check(entry.value("name", "") == "Activation Medium: Still Attack" && !entry.contains("_keep") && !entry.contains("bonus") &&
              !entry.contains("_bonus") && !entry.contains("_cooldown_assumed") && !asked,
          "a medium with no Cooldown/Duration bonus (Still Attack) gets no bonus question on import");
}

// The owner's 2026-12-04 Inverse Image (Bladerunner page, slot column 6, row 2): its effects come as 1224626001 (+3%
// micro), 1224626011 (+71% medium) and 1224626021 (+50% legendary); before, only the 21/31/41 ids were known and the
// first two were dropped. An unknown id of the family goes by its place (micro, medium, legendary).
void checkInverseEffectIds(const std::function<gamelog::Character(const std::string&)>& import) {
    auto page = [&](const std::string& second) {
        const gamelog::Character c = import(
            "+geniusInfos+info+1+geniusCareerId [33]\n"
            "|           |    | +prismInfo+geniusId [33060200]\n"
            "|           |    | |         +item+FixedBaseAffix+1+Id [1224626001]\n"
            "|           |    | |         |    |              | +DynArgs+1 [3.0]\n"
            "|           |    | |         |    |              +2+Id [" + second + "]\n"
            "|           |    | |         |    |              | +DynArgs+1 [71.0]\n"
            "|           |    | |         |    |              +3+Id [1224626021]\n"
            "|           |    | |         |    |              | +DynArgs+1 [50.0]\n"
            "|           |    | |         |    +BaseId [360701]\n"
            "|           |    | +geniusList+1+geniusId [33010100]\n"
            "|           |    | |          | +position+x [1]\n"
            "|           |    | |          | |        +y [1]\n"
            "|           |    | |          | +point [2]\n"
            "+playerData+HeroPurchaseId [8003]\n"
            "|          +Level [99]\n"
            "|          +HeroId [1300]\n");
        return c.talents.is_array() && c.talents.size() == 1 ? c.talents[0].value("inverse", nlohmann::json()) : nlohmann::json();
    };
    const nlohmann::json want = {{"slot", {5, 1}}, {"micro", 3.0}, {"medium", 71.0}, {"legendary", 50.0}};
    const nlohmann::json known = page("1224626011"), unknown = page("1224626091");
    if (known != want) std::printf("    imported: %s\n", known.dump().c_str());
    check(known == want, "a game-log Inverse Image reads its 1224626001/11/21 effects (micro, medium, legendary)");
    check(unknown == want, "an Inverse Image effect id not known yet goes by its place in the list");
}

void checkInverseImport(std::string log, const std::function<gamelog::Character(const std::string&)>& import) {
    checkCutOffLevels(import);
    checkInverseEffectIds(import);
    checkMediumWithoutBonus(import);
    const gamelog::Character inverseChar = import(log);
    const nlohmann::json inversePage =
        inverseChar.talents.is_array() && inverseChar.talents.size() == 1 ? inverseChar.talents[0] : nlohmann::json();
    check(inversePage.is_object() && !inversePage.contains("prism") &&
              inversePage["inverse"] == nlohmann::json({{"slot", {5, 0}}, {"micro", -100.0}, {"medium", -100.0}, {"legendary", 50.0}}) &&
              inversePage["nodes"] == nlohmann::json::array({nlohmann::json::array({0, 0, 2}), nlohmann::json::array({0, 4, 1})}),
          "a game-log Inverse Image reads its slot and tempered effects, and its reflected talents stay on their cells");
    log.replace(log.find("1224626041"), 10, "1224626043");
    log.replace(log.find("[-100.0]", log.find("1224626043")), 8, "[63.0]");
    const gamelog::Character c = import(log);
    check(c.talents.is_array() && c.talents.size() == 1 && c.talents[0]["inverse"].value("medium", 0.0) == 63.0 &&
              c.talents[0]["inverse"].value("legendary", 0.0) == 50.0,
          "a game-log Inverse Image reads its affixes whatever their tier digit");
}

// Gear from the game log: a crafted STR Helmet and a Crosser with one corroded line, worn in game slots 1 and 2.
void checkGameLogGear(const Selftest& self) {
    const CraftData& data = self.data;
    const std::string log =
        "[2026.10.26] LogTemp: role data\n"
        "|   +equip+1+PageId [-1]\n"
        "|   |     | +Item+Level [100]\n"
        "|   |     | |    +BaseId [999]\n"
        "|   |     | |    +Prefix+1+Id [104700001]\n"
        "|   |     | |    |      | +DynArgs+1 [200.0]\n"
        "|   |     | |    +Suffix+1+Id [104700101]\n"
        "|   |     | |    |      | +DynArgs+1 [300.0]\n"
        "|   |     | |    +BaseAffix+1+Id [77]\n"
        "|   |     | |    |         | +DynArgs+1 [60.0]\n"
        "|   |     | +Index [1]\n"
        "|   |     +2+PageId [-1]\n"
        "|   |     | +Item+UniqueItmId [888]\n"
        "|   |     | |    +Prefix+1+Id [51230110]\n"
        "|   |     | |    |      | +DynArgs+1 [85.0]\n"
        "|   |     | +Index [2]\n"
        "[2026.10.26] LogTemp: done\n";
    const auto worn = gamelog::wornItems(log);
    check(worn.size() == 2 && worn[0].slot == "Helmet" && worn[0].prefixes.size() == 1 &&
              worn[0].prefixes[0].values == std::vector<double>{200} && worn[1].slot == "Main Hand" && worn[1].legendary == 888,
          "the game log's worn items are read with their slots and rolls");
    const nlohmann::json ids = {
        {"bases", {{"999", {{"type", "STR Helmet"}, {"name", "Ranger's Broken Mask"}}}}},
        {"legendaries", {{"888", {{"name", "Crosser"}}}}},
        {"affixes", {{"77", "+(54\xE2\x80\x93" "74) Max Life"}}},
    };
    const auto imported = gamelog::importGear(worn, data, ids);
    for (const auto& i : imported)
        for (const auto& n : i.notes) std::cout << "    import note: " << n << "\n";
    check(imported.size() == 2 && imported[0].craft.value("kind", "") == "crafted" &&
              imported[0].craft["prefixes"].size() == 1 && imported[0].craft["prefixes"][0].value("tier", "") == "1" &&
              imported[0].craft["base_affixes"].size() == 1 && imported[1].craft["corrosion"] == "arrogance" &&
              imported[1].craft["legendary"]["lines"][0].value("corroded", false),
          "the game log's items become crafter blocks (tier from the id, corroded legendary line)");
    check(std::none_of(imported.begin(), imported.end(), [](const gamelog::Imported& i) {
              return std::any_of(i.notes.begin(), i.notes.end(), [](const std::string& n) { return n.find("no rolls") != std::string::npos; });
          }),
          "items with every roll logged get no missing-roll note");
    checkRolllessImport(data, ids);
    nlohmann::json logBuild = nlohmann::json::object();
    GearEditor logTab(data);
    logTab.setBuild(&logBuild);
    std::vector<std::pair<std::string, nlohmann::json>> items;
    for (const auto& i : imported) items.push_back({i.slot, i.craft});
    logTab.importItems(items);
    std::cout << "    imported items: " << logBuild["items"].dump() << "\n";
    auto hasLine = [&](const std::string& slot, const std::string& line) {
        for (const auto& it : logBuild["items"])
            if (it.value("slot", "") == slot)
                for (const auto& l : it["lines"])
                    if (l == line) return true;
        return false;
    };
    check(logBuild["items"].size() == 2 && hasLine("Helmet", "+200 Max Life") && hasLine("Helmet", "+60 Max Life") &&
              hasLine("Main Hand", "+85% Gear Physical Damage"),
          "imported game-log items are worn with their rolled lines");
    checkPrayerImport(data, ids);
    checkRolledGraftImport(data);

    // The owner's worn items (2026-10-28 log), with the real id table: tier 80 is the corroded T0 ("0+"), a two-part
    // base affix and Blending line ("Immune to Slow Immune to Weaken" in the id table, " | " in ours), a shield's
    // TOWER line under another group's id, a corroded Vorax limb with no corroded organ, a ring affix tier tlidb
    // lacks (T7), and a corroded legendary belt with a Blending line.
    const std::string ownerLog =
        "|   +wearItems+1+PageId [-1]\n"
        "|   |         | +Item+BaseId [4531]\n"
        "|   |         | |    +Level [100]\n"
        "|   |         | |    +Corrode [true]\n"
        "|   |         | |    +Prefix+1+Id [130200080]\n"
        "|   |         | |    |      | +DynArgs+1 [4.0]\n"
        "|   |         | |    +Suffix+1+Id [140200080]\n"
        "|   |         | |    |      | +DynArgs+1 [76.0]\n"
        "|   |         | +Index [5]\n"
        "|   |         +2+PageId [-1]\n"
        "|   |         | +Item+BaseId [4411]\n"
        "|   |         | |    +Level [100]\n"
        "|   |         | |    +ChipAffix+1+Id [160584082]\n"
        "|   |         | |    |         | +DynArgs+1 [25.0]\n"
        "|   |         | |    |         | |       +2 [-25.0]\n"
        "|   |         | +Index [3]\n"
        "|   |         +3+PageId [-1]\n"
        "|   |         | +Item+BaseId [4731]\n"
        "|   |         | |    +Level [100]\n"
        "|   |         | |    +BaseAffix+1+Id [1502317]\n"
        "|   |         | |    +EnchantAffixs+1+Id [3502008]\n"
        "|   |         | +Index [8]\n"
        "|   |         +4+PageId [-1]\n"
        "|   |         | +Item+BaseId [380004]\n"
        "|   |         | |    +Level [89]\n"
        "|   |         | |    +Corrode [true]\n"
        "|   |         | |    +cost [61]\n"
        "|   |         | |    +Prefix+1+Id [51413051]\n"
        "|   |         | |    |      | +DynArgs+1 [19.0]\n"
        "|   |         | |    |      +2+Id [251320900]\n"
        "|   |         | |    |      | +DynArgs+1 [3.0]\n"
        "|   |         | +Index [4]\n"
        "|   |         +5+PageId [-1]\n"
        "|   |         | +Item+BaseId [4643]\n"
        "|   |         | |    +Level [90]\n"
        "|   |         | |    +Suffix+1+Id [110210007]\n"
        "|   |         | |    |      | +DynArgs+1 [11.0]\n"
        "|   |         | +Index [6]\n";
    const auto ownerItems = gamelog::importGear(gamelog::wornItems(ownerLog), data, data.itemIds);
    std::map<std::string, const gamelog::Imported*> bySlot;
    std::vector<std::string> ownerNotes;
    for (const auto& i : ownerItems) {
        bySlot[i.slot] = &i;
        for (const auto& n : i.notes) {
            std::cout << "    owner item note: " << n << "\n";
            ownerNotes.push_back(n);
        }
    }
    auto craftOf = [&](const std::string& slot) { return bySlot.contains(slot) ? bySlot[slot]->craft : nlohmann::json(); };
    const nlohmann::json pendant = craftOf("Amulet"), shield = craftOf("Off Hand"), belt = craftOf("Belt"),
                         limb = craftOf("Chest"), ring = craftOf("Ring 1");
    check(pendant.is_object() && pendant["prefixes"].size() == 1 && pendant["prefixes"][0].value("tier", "") == "0+" &&
              pendant["suffixes"].size() == 1 && pendant["suffixes"][0].value("tier", "") == "0+" &&
              pendant.value("corrosion", "") == "void",
          "a game-log affix tier 80 is the corroded T0 (0+), and a corroded crafted item reads as Void");
    check(shield.is_object() && shield.contains("tower") &&
              shield["tower"].value("text", "").starts_with("Converts 25% of Physical Damage taken"),
          "a shield's TOWER line is found under another gear group's id");
    check(belt.is_object() && belt["base_affixes"].size() == 1 &&
              belt["base_affixes"][0].value("text", "") == "Immune to Slow | Immune to Weaken" && belt.contains("blending") &&
              belt["blending"].value("text", "").starts_with("[Bunch]"),
          "two-part base affix and Blending lines match the id table's text");
    check(limb.is_object() && limb.value("corrosion", "") == "festered" && limb.contains("organ"),
          "a corroded Vorax limb with no corroded organ reads as Festered");
    checkOwnerRingTier(ring, ownerNotes);
    check(std::none_of(ownerNotes.begin(), ownerNotes.end(), [](const std::string& n) { return n.find("left out") != std::string::npos || n.find("check it") != std::string::npos; }),
          "the owner's worn crafted items import with no left-out lines");
    check(std::count_if(ownerItems.begin(), ownerItems.end(), [](const gamelog::Imported& i) { return i.energy == 61; }) == 1 &&
              std::count_if(ownerItems.begin(), ownerItems.end(), [](const gamelog::Imported& i) { return i.energy == 0; }) ==
                  static_cast<long long>(ownerItems.size()) - 1,
          "a worn item's Energy is the log's \"cost\" (none logged: 0)");
    const std::string omniLog =
        "|   +wearItems+1+PageId [-1]\n"
        "|   |         | +Item+BaseId [4725]\n"
        "|   |         | |    +UniqueItmId [113342]\n"
        "|   |         | |    +Corrode [true]\n"
        "|   |         | |    +Prefix+1+Id [51534210]\n"
        "|   |         | |    |      | +DynArgs+1 [54.0]\n"
        "|   |         | |    |      +2+Id [51534221]\n"
        "|   |         | |    |      | +DynArgs+1 [20.0]\n"
        "|   |         | |    |      +3+Id [51534240]\n"
        "|   |         | |    |      | +DynArgs+1 [78.0]\n"
        "|   |         | |    +EnchantAffixs+1+Id [3704000]\n"
        "|   |         | +Index [8]\n";
    const auto omni = gamelog::importGear(gamelog::wornItems(omniLog), data, data.itemIds);
    for (const auto& n : omni.empty() ? std::vector<std::string>() : omni[0].notes) std::cout << "    omni note: " << n << "\n";
    check(omni.size() == 1 && omni[0].craft.value("corrosion", "") == "desecration" && omni[0].notes.empty() &&
              omni[0].craft.contains("blending") && omni[0].craft["blending"].value("text", "").starts_with("[Divine Grace]"),
          "a legendary with two corroded lines reads as Desecration without a warning, and keeps its blend (the id "
          "table names Divine Grace only)");
    nlohmann::json omniBuild = nlohmann::json::object();
    GearEditor omniTab(data);
    omniTab.setBuild(&omniBuild);
    omniTab.importItems({{omni[0].slot, omni[0].craft}}, {37});
    std::cout << "    omni item: " << omniBuild["items"].dump() << "\n";
    check(omniBuild["items"].size() == 1 && omniBuild["items"][0].value("energy", 0) == 37 &&
              omniBuild["inventory"][0].value("energy", 0) == 37,
          "an imported item keeps the log's Energy, worn and in the inventory");
    bool graceLines = false, fixedLine = false;
    for (const auto& omniItem : omniBuild["items"])
        for (const auto& l : omniItem["lines"]) {
            graceLines |= l.get<std::string>().starts_with("[Divine Grace] Changes the base effect of all Blessings");
            fixedLine |= l == "Max stacks of each Blessing: 4";
        }
    check(graceLines && fixedLine, "a legendary belt's blend becomes its lines in the build");
}

// The owner's copy of the alpha tester's Ranger page (2026-10-28): a prism replacing the core talent, on a
// page with a core talent, crashed alpha 8 (its core became a string).
void checkTalentImport(const Selftest& self, const nlohmann::json& skillJson, const nlohmann::json& boards) {
    const CraftData& data = self.data;
    const std::filesystem::path& json = self.json;
    const std::string rangerLog =
        "+geniusInfos+info+1+geniusCareerId [43]\n"
        "|           |    | +geniusList+1+geniusId [43010300]\n"
        "|           |    | |          | +point [3]\n"
        "|           |    | |          | +position+x [3]\n"
        "|           |    | |          | |        +y [1]\n"
        "|           |    | +prismInfo+geniusId [43060200]\n"
        "|           |    | |         +item+BaseAttrAffix+1+Id [1204509011]\n"
        "|           |    | |         |    +BaseAffix+1+Id [1204210141]\n"
        "|           |    | |         |    +Prefix+1+Id [1234308011]\n"
        "|           |    | |         |    |      +2+Id [1234300081]\n"
        "|           |    | +bonusGeniusInfo+1+key [0]\n"
        "|           |    |                 | +value+geniusId [43001100]\n"
        "+playerData+HeroPurchaseId [8003]\n"
        "|          +Level [97]\n"
        "|          +HeroId [1300]\n";
    const auto ranger = gamelog::importCharacter(rangerLog, skillJson, boards, readJson(json / "hero_traits.json"),
                                                 readJson(json / "item_ids.json"), data.prisms);
    const nlohmann::json page = ranger.talents.is_array() && ranger.talents.size() == 1 ? ranger.talents[0] : nlohmann::json();
    // The owner's Elementalist page (2026-10-28): an Inverse Image at column 6, row 1 (Micro and Medium -100,
    // Legendary +50) and a reflected talent at column 1, row 5 carrying the id of column 7, row 1.
    const std::string inverseLog =
        "+geniusInfos+info+1+geniusCareerId [33]\n"
        "|           |    | +prismInfo+geniusId [33060100]\n"
        "|           |    | |         +item+FixedBaseAffix+1+Id [1224626031]\n"
        "|           |    | |         |    |              | +DynArgs+1 [-100.0]\n"
        "|           |    | |         |    |              +2+Id [1224626041]\n"
        "|           |    | |         |    |              | +DynArgs+1 [-100.0]\n"
        "|           |    | |         |    |              +3+Id [1224626021]\n"
        "|           |    | |         |    |              | +DynArgs+1 [50.0]\n"
        "|           |    | |         |    +BaseId [360701]\n"
        "|           |    | +geniusList+1+geniusId [33010100]\n"
        "|           |    | |          | +position+x [1]\n"
        "|           |    | |          | |        +y [1]\n"
        "|           |    | |          | +point [2]\n"
        "|           |    | |          +2+position+x [5]\n"
        "|           |    | |          | |        +y [1]\n"
        "|           |    | |          | +geniusId [33070100]\n"
        "|           |    | |          | +isMapping [true]\n"
        "|           |    | |          | +effectEnhance [50]\n"
        "|           |    | |          | +point [1]\n"
        "+playerData+HeroPurchaseId [8003]\n"
        "|          +Level [99]\n"
        "|          +HeroId [1300]\n";
    checkCanvasTierLines(readJson(json / "skills.json"));
    checkReplacementCoreImport(rangerLog, [&](const std::string& log) {
        return gamelog::importCharacter(log, skillJson, boards, readJson(json / "hero_traits.json"), readJson(json / "item_ids.json"), data.prisms);
    });
    checkInverseImport(inverseLog, [&](const std::string& log) {
        return gamelog::importCharacter(log, skillJson, boards, readJson(json / "hero_traits.json"), readJson(json / "item_ids.json"), data.prisms);
    });
    // Cut after 30 talents (the owner's Elementalist page): the reflected cell at column 1, row 4, where the board
    // has no node, is named for checking.
    std::string cutLog = inverseLog;
    cutLog.replace(cutLog.find("+playerData"), 0, "|           |    | |          +31+...\n");
    const auto cutChar = gamelog::importCharacter(cutLog, skillJson, boards, readJson(json / "hero_traits.json"),
                                                  readJson(json / "item_ids.json"), data.prisms);
    check(std::any_of(cutChar.talentNotes.begin(), cutChar.talentNotes.end(),
                      [](const std::string& n) { return n.find("column 1, row 4 (reflected)") != std::string::npos; }),
          "a cut-off page with an Inverse Image names the reflected cells the log left out");
    // The owner's Steel Vanguard prism (2026-10-28): Towering Presence, a 3x4 area, +6% Aura Effect for Legendary
    // Medium talents, and the Towering Presence mutation, whose id text has "Weapon 's".
    const std::string mutatedLog =
        "+geniusInfos+info+1+geniusCareerId [62]\n"
        "|           |    | +prismInfo+geniusId [62050300]\n"
        "|           |    | |         +item+Prefix+1+Id [1234308021]\n"
        "|           |    | |         |    |      +2+Id [1234300521]\n"
        "|           |    | |         |    |      +3+Id [1234333209]\n"
        "|           |    | |         |    +BaseAttrAffix+1+Id [1204509011]\n"
        "|           |    | |         |    +BaseAffix+1+Id [1204210091]\n"
        "|           |    | +bonusGeniusInfo+1+key [0]\n"
        "|           |    | |               | +value+geniusId [62001100]\n"
        "+playerData+HeroPurchaseId [8003]\n"
        "|          +Level [99]\n"
        "|          +HeroId [1300]\n";
    const auto mutatedChar = gamelog::importCharacter(mutatedLog, skillJson, boards, readJson(json / "hero_traits.json"),
                                                      readJson(json / "item_ids.json"), data.prisms);
    const nlohmann::json mutated =
        mutatedChar.talents.is_array() && mutatedChar.talents.size() == 1 ? mutatedChar.talents[0].value("prism", nlohmann::json())
                                                                          : nlohmann::json();
    check(mutatedChar.talentNotes.empty() && mutated.is_object() && mutated.value("rarity", "") == "legendary" &&
              mutated.value("area", "") == "3x4" && mutated["slot"] == nlohmann::json::array({4, 2}) &&
              mutated.value("slot3_text", "").find("[Towering Presence]") != std::string::npos &&
              mutated.value("slot2_text", "").find("Aura Effect") != std::string::npos && !mutated.contains("core_replace"),
          "a game-log mutated prism keeps its area, slot 2 and slot 3 affixes (id text spacing ignored)");
    check(page.is_object() && page["core"].is_array() && page["core"].size() == 1 &&
              page["core"][0] == "Unmatched Valor" && page.contains("prism"),
          "a game-log prism replacing the core talent leaves the page's core a list of that one talent");
    // The owner's Bing (2026-10-28): a tree without links writes only the picked ids; Creative Genius's level 45
    // holds two node groups, Inspiration Overflow (82001x) first and Super Sonic Protocol (82004x) second.
    const std::string bingLog =
        "+heroCharacterv3OverView+skillOverView\n"
        "|                       +heroPurchaseId [4002]\n"
        "|                       +pointOverView+heroCharacterPointDefaultActive [true]\n"
        "|                       |             +activeId+1 [820041]\n"
        "|                       |             |        +2 [820011]\n"
        "+playerData+HeroPurchaseId [4002]\n"
        "|          +Level [98]\n"
        "|          +HeroId [810]\n";
    const auto bing = gamelog::importCharacter(bingLog, skillJson, boards, readJson(json / "hero_traits.json"), nlohmann::json::object());
    check(bing.traits.is_object() && bing.traits.value("tree", "") == "Creative_Genius" &&
              bing.traits["picks"] == nlohmann::json::array({"Inspiration Overflow", "", ""}) &&
              bing.traits["picks_b"] == nlohmann::json::array({"Super Sonic Protocol", "", ""}),
          "game-log trait picks without a tree (Bing's activeId) land in their level groups");
}

// Hero Memories in the log: Memory Revival, the Base Trait slot, fixed T0 affixes; and the Scent Bottles' Ingredients.
void checkMemoryImport(const Selftest& self, const nlohmann::json& skillJson, const nlohmann::json& boards) {
    const CraftData& data = self.data;
    const tob::GameData& game = self.game;
    const std::filesystem::path& json = self.json;
    {
        // Memory Revival lifted a fixed affix past the pool (owner): T0 Critical Strike Rating +128%, which tlidb
        // lacks (402155900; T1 is 402155901, +80%). The log's value is kept, and the Hero tab keeps the tier.
        // Also a T0 Critical Strike Damage (in game +(60–68)%, owner's screenshot; tlidb stops at T1), and a base
        // stat Memory Revival raised by 60% (owner): Movement Speed 30 at Ultimate level 50 -> 48.
        const nlohmann::json upIds = {{"memories",
                                       {{"402155901", "+80% Critical Strike Rating"},
                                        {"402155701", "+(38\xE2\x80\x93" "42)% Critical Strike Damage"}}}};
        const std::string upLog =
            "+reminiscenceOverView+reminiscence+1+index [3]\n"
            "|                    |            | +detail+ReminiscenceLevel [50]\n"
            "|                    |            | |      +RareValue [5]\n"
            "|                    |            | |      +BaseAttrAffix+1+Id [403113501]\n"
            "|                    |            | |      |             | +DynArgs+1 [48.0]\n"
            "|                    |            | |      +BaseAffix+1+Id [402155900]\n"
            "|                    |            | |      |         | +DynArgs+1 [128.0]\n"
            "|                    |            | |      |         +2+Id [402155700]\n"
            "|                    |            | |      |         | +DynArgs+1 [64.0]\n";
        const auto up = gamelog::importCharacter(upLog, skillJson, boards, readJson(json / "hero_traits.json"), upIds);
        nlohmann::json upBuild = nlohmann::json::object();
        gamelog::applyCharacter(upBuild, up);
        HeroEditor upHero(game.traits, data.crafting);
        upHero.setBuild(&upBuild);
        upHero.refreshMemoryLines();
        const nlohmann::json progress = upBuild["hero_memories"][2];
        std::cout << "    upgraded memory: " << progress.dump() << "\n";
        const auto upLines = progress.value("lines", nlohmann::json::array());
        check(progress["memory"]["fixed"].size() == 2 && progress["memory"]["fixed"][0].value("tier", "") == "0" &&
                  progress["memory"]["fixed"][0].value("upgraded", false) &&
                  std::find(upLines.begin(), upLines.end(), "+128% Critical Strike Rating") != upLines.end(),
              "a Hero Memory affix Memory Revival raised past tlidb's tiers keeps its tier and logged value");
        check(progress["memory"]["fixed"][1].value("tier", "") == "0" &&
                  progress["memory"]["fixed"][1].value("text", "").find("(60") != std::string::npos &&
                  std::find(upLines.begin(), upLines.end(), "+64% Critical Strike Damage") != upLines.end(),
              "a fixed T0 the game has and tlidb lacks (Critical Strike Damage 60-68%) comes from the owner's table");
        check(progress["memory"].value("base_boost", false) &&
                  std::find(upLines.begin(), upLines.end(), "+48% Movement Speed") != upLines.end(),
              "a logged base stat 60% above its curve value reads as Memory Revival's base affix boost");
    }
    {
        // Memory Revival in the log (the owner's Origin memory, 2026-11-01): AwakenAffix names the Revived Affix by
        // its tlidb id, 500201200 "Artificial Moon: Origin". It becomes the memory's revival; a memory the log gives
        // without one loses the build's.
        const nlohmann::json awakenIds = {{"memories", {{"402175901", "+10% Movement Speed"}}},
                                          {"affixes", {{"500201200", "Artificial Moon: Origin"}}}};
        const std::string awakenLog =
            "+reminiscenceOverView+reminiscence+1+index [1]\n"
            "|                    |            | +detail+ReminiscenceLevel [50]\n"
            "|                    |            | |      +RareValue [5]\n"
            "|                    |            | |      +AwakenType [3]\n"
            "|                    |            | |      +AwakenAffix+1+Id [500201200]\n"
            "|                    |            | |      |           | +DynArgs+1 [-60.0]\n"
            "|                    |            | |      +BaseAffix+1+Id [402175901]\n"
            "|                    |            | |      |         | +DynArgs+1 [10.0]\n"
            "|                    |            +2+index [2]\n"
            "|                    |            | +detail+ReminiscenceLevel [50]\n"
            "|                    |            | |      +RareValue [5]\n"
            "+heroCharacterv3OverView+defaultReminis+typeRequire [1]\n"
            "|                       |              +detail+ReminiscenceLevel [40]\n"
            "|                       |              |      +RareValue [4]\n"
            "|                       |              |      +BaseId [71001]\n"
            "|                       |              |      +BaseAffix+1+Id [402175901]\n"
            "|                       |              |      |         | +DynArgs+1 [10.0]\n"
            "|                       |              +affixBoost [-60]\n";
        const nlohmann::json revivals = data.crafting.value("memory_revival", nlohmann::json::array());
        const auto awaken = gamelog::importCharacter(awakenLog, skillJson, boards, readJson(json / "hero_traits.json"),
                                                     awakenIds, nullptr, revivals);
        nlohmann::json awakenBuild = {{"hero_memories", {{{"slot", "Discipline"}, {"name", "Memory of Discipline"},
                                                          {"revival", {{"text", "stale"}, {"values", nlohmann::json::array()}}}}}}};
        gamelog::applyCharacter(awakenBuild, awaken);
        std::cout << "    revived memory: " << awakenBuild["hero_memories"].dump() << "\n";
        const nlohmann::json* origin = nullptr;
        const nlohmann::json* discipline = nullptr;
        for (const auto& m : awakenBuild["hero_memories"]) {
            if (m.value("slot", "") == "Origin") origin = &m;
            if (m.value("slot", "") == "Discipline") discipline = &m;
        }
        check(origin && origin->contains("revival") &&
                  (*origin)["revival"].value("text", "").starts_with("[Artificial Moon: Origin]") && awaken.heroNotes.empty(),
              "a game log's Memory Revival (AwakenAffix) is read as the memory's Revived Affix");
        check(discipline && !discipline->contains("revival"), "a logged memory with no revival drops the build's revival");
        // Artificial Moon's Base Trait slot holds a Legendary Origin memory (log "defaultReminis"); the Hero tab
        // keeps it as its fourth memory.
        HeroEditor awakenHero(game.traits, data.crafting);
        awakenHero.setBuild(&awakenBuild);
        awakenHero.refreshMemoryLines();
        const nlohmann::json& worn = awakenBuild["hero_memories"];
        std::cout << "    base slot memory: " << (worn.size() > 3 ? worn[3].dump() : std::string("none")) << "\n";
        check(worn.size() == 4 && worn[3].value("slot", "") == "Base" && worn[3].value("name", "") == "Memory of Origin" &&
                  worn[3]["memory"].value("level", 0) == 40 && worn[3]["memory"].value("rarity", 0) == 3 &&
                  worn[3]["memory"]["fixed"].size() == 1,
              "the memory in a revival's Base Trait slot is imported from the game log");
    }
    {
        // A log with the memories but no Base Trait slot: the build's Base memory (here a sample's) goes.
        const std::string plainLog =
            "+reminiscenceOverView+reminiscence+1+index [1]\n"
            "|                    |            | +detail+ReminiscenceLevel [50]\n"
            "|                    |            | |      +RareValue [5]\n"
            "|                    |            | |      +BaseAffix+1+Id [402175901]\n"
            "|                    |            | |      |         | +DynArgs+1 [10.0]\n";
        const nlohmann::json plainIds = {{"memories", {{"402175901", "+10% Movement Speed"}}}};
        const auto plain = gamelog::importCharacter(plainLog, skillJson, boards, readJson(json / "hero_traits.json"), plainIds);
        nlohmann::json sample = {{"hero_memories", {{{"slot", "Base"}, {"name", "Memory of Origin"},
                                                     {"memory", {{"level", 40}}}}}}};
        gamelog::applyCharacter(sample, plain);
        bool baseLeft = false;
        for (const auto& m : sample["hero_memories"]) baseLeft = baseLeft || m.value("slot", "") == "Base";
        check(!baseLeft, "a log without a Base Trait slot memory removes the build's");

        // A build opened with Artificial Moon but nothing in its slot keeps the slot empty: a spare Origin memory in
        // the inventory is not put in (owner, 2026-11-01: a share code got one unasked).
        std::string revivalsMoon;
        for (const auto& r : data.crafting.value("memory_revival", nlohmann::json::array()))
            if (r.value("text", "").starts_with("[Artificial Moon: Origin]")) revivalsMoon = r.value("text", "");
        nlohmann::json opened = {{"hero", "Spacetime Witness|Youga"}, {"traits", {{"tree", "The_Ultimate_One"}}},
                                 {"hero_memories", {{{"slot", "Origin"}, {"name", "Memory of Origin"}, {"lines", nlohmann::json::array()},
                                                     {"memory", {{"rarity", 4}, {"level", 50}, {"base", 0},
                                                                 {"fixed", nlohmann::json::array()}, {"random", nlohmann::json::array()}}},
                                                     {"revival", {{"text", revivalsMoon}, {"values", nlohmann::json::array()}}}}}},
                                 {"memory_inventory", {{{"id", 900}, {"name", "Memory of Origin"}, {"lines", nlohmann::json::array()},
                                                        {"memory", {{"rarity", 3}, {"level", 40}, {"base", 0},
                                                                    {"fixed", nlohmann::json::array()}, {"random", nlohmann::json::array()}}}}}}};
        HeroEditor openedHero(game.traits, data.crafting);
        openedHero.setBuild(&opened);
        // Wearing the revived memory again reloads the memories, which once filled the slot from the inventory.
        openedHero.wearMemory(0, opened["memory_equipped"].value("Origin", 0LL));
        const nlohmann::json& openedMemories = opened["hero_memories"];
        check((openedMemories.size() < 4 || !openedMemories[3].contains("memory")) &&
                  !opened.value("memory_equipped", nlohmann::json::object()).contains("Base"),
              "an opened build's empty Base Trait slot stays empty (no spare memory put in)");
    }
    {
        // Scent Bottle Ingredients (the owner's Sage, 2026-11-01): the bottle in Active Skill slot 2 picked options
        // 1134, 1214 and 1313, which are Scattered Spore, Resilient Moss and Husk (owner).
        const std::string scentLog =
            "+customSkillSlots+customSkillSlots+1+customId [1]\n"
            "|                |                | +state [CustomSlotState_Active]\n"
            "|                |                | +materialSlots+1+key [1]\n"
            "|                |                | |             | +value+chooseOptionId [1134]\n"
            "|                |                | |             | |     +index [1]\n"
            "|                |                | |             +2+key [3]\n"
            "|                |                | |             | +value+chooseOptionId [1313]\n"
            "|                |                | |             | |     +index [3]\n"
            "|                |                | |             +3+key [2]\n"
            "|                |                | |             | +value+chooseOptionId [1214]\n"
            "|                |                | |             | |     +index [2]\n"
            "|                |                | +id [2]\n";
        const auto scent = gamelog::importCharacter(scentLog, skillJson, boards, readJson(json / "hero_traits.json"));
        nlohmann::json scentBuild = {{"skills", {{"active", {{{"name", "True Flame Immolation"}},
                                                             {{"name", "Scorpion Stinger Distillate"}}}}}}};
        gamelog::applyCharacter(scentBuild, scent);
        std::cout << "    imported ingredients: " << scentBuild["skills"]["active"][1].dump() << "\n";
        check(scentBuild["skills"]["active"][1].value("ingredients", nlohmann::json::array()) ==
                      nlohmann::json({"Scattered Spore", "Resilient Moss", "Husk"}) &&
                  !scentBuild["skills"]["active"][0].contains("ingredients") && scent.heroNotes.empty(),
              "a Sage's Scent Bottle Ingredients are read from the game log");
    }
    {
        // A T0 fixed affix whose in-game line adds a second one (owner's pool screenshots, 2026-10-27): T0 Immune
        // to Slow is "Immune to Slow | +6% additional damage". Its id is T1's minus 1 (402173801 -> 402173800); the
        // owner's table names the line, and each part is its own engine line.
        const nlohmann::json slowIds = {{"memories", {{"402173801", "Immune to Slow"}}}};
        const std::string slowLog =
            "+reminiscenceOverView+reminiscence+1+index [1]\n"
            "|                    |            | +detail+ReminiscenceLevel [50]\n"
            "|                    |            | |      +RareValue [5]\n"
            "|                    |            | |      +BaseAffix+1+Id [402173800]\n"
            "|                    |            | |      |         | +DynArgs+1 [6.0]\n";
        const auto slow = gamelog::importCharacter(slowLog, skillJson, boards, readJson(json / "hero_traits.json"), slowIds);
        nlohmann::json slowBuild = nlohmann::json::object();
        gamelog::applyCharacter(slowBuild, slow);
        HeroEditor slowHero(game.traits, data.crafting);
        slowHero.setBuild(&slowBuild);
        slowHero.refreshMemoryLines();
        const auto slowLines = slowBuild["hero_memories"][0].value("lines", nlohmann::json::array());
        std::cout << "    T0 Slow memory lines: " << slowLines.dump() << "\n";
        check(std::find(slowLines.begin(), slowLines.end(), "Immune to Slow") != slowLines.end() &&
                  std::find(slowLines.begin(), slowLines.end(), "+6% additional damage") != slowLines.end(),
              "a logged T0 fixed affix reads as the owner's in-game line, split into its own lines");
    }
    {
        // A two-line random affix: the id table joins its lines with a space, the pool with " | ", and the import left the
        // affix out without a word (a player's Epic Progress memory, their in-game card, 2027-01-01).
        const std::string speedLog =
            "+reminiscenceOverView+reminiscence+1+index [3]\n"
            "|                    |            | +detail+ReminiscenceLevel [40]\n"
            "|                    |            | |      +RareValue [4]\n"
            "|                    |            | |      +Suffix+1+Id [402171301]\n"
            "|                    |            | |      |      | +DynArgs+1 [14.0]\n"
            "|                    |            | |      |      +2+Id [402170902]\n"
            "|                    |            | |      |      | +DynArgs+1 [34.0]\n";
        const auto speed = gamelog::importCharacter(speedLog, skillJson, boards, readJson(json / "hero_traits.json"), readJson(json / "item_ids.json"));
        nlohmann::json speedBuild = nlohmann::json::object();
        gamelog::applyCharacter(speedBuild, speed);
        HeroEditor speedHero(game.traits, data.crafting);
        speedHero.setBuild(&speedBuild);
        speedHero.refreshMemoryLines();
        const nlohmann::json& speedMemory = speedBuild["hero_memories"][2];
        const auto speedLines = speedMemory.value("lines", nlohmann::json::array());
        std::cout << "    two-line random affix: " << speedMemory.dump() << "\n";
        auto hasLine = [&](const char* line) { return std::find(speedLines.begin(), speedLines.end(), line) != speedLines.end(); };
        check(speedMemory["memory"]["random"].size() == 2 && hasLine("+14% Attack and Cast Speed") &&
                  hasLine("+14% Minion Attack and Cast Speed") && hasLine("+34% Minion Critical Strike Damage"),
              "a logged two-line Hero Memory affix keeps both its lines");
    }
}

// The Pact page (owner, 2026-10-26): area 1 is the first battle Pactspirit (Witch of the Night, 21230), area 3 the
// third (Preserver of Eternity, 5330); node area*100+point, points 1-6 Micro, 7-9 Medium, index = point - 1.
// Witch's point 1 is listed without a Fate (the build's Block Ratio there goes), point 2 has one; Preserver,
// new to the build, gets Kismet: Stone Bear on point 9.
void checkPactImport(const Selftest& self) {
    const CraftData& data = self.data;
    const std::filesystem::path& json = self.json;
    const std::string pactLog =
        "+ContractInfosV2+schemeIndex [7]\n"
        "|               +pointDatas+1+contractPointId [102]\n"
        "|               |          | +selectContract [2]\n"
        "|               |          | +tattoInfo+BaseAffix+1+Id [100350102]\n"
        "|               |          | |         |         | +DynArgs+1 [2.0]\n"
        "|               |          +2+contractPointId [101]\n"
        "|               |          | +selectContract [1]\n"
        "|               |          +3+contractPointId [309]\n"
        "|               |          | +tattoInfo+BaseAffix+1+Id [100350536]\n"
        "|               +ContractDatas+1+servantId [21230]\n"
        "|               |             | +areaId [1]\n"
        "|               |             +2+servantId [5330]\n"
        "|               |             | +areaId [3]\n";
    const nlohmann::json pactIds = {{"fates",
                                     {{"100350102", "+(1\xE2\x80\x93" "3)% Block Ratio"},
                                      {"100350536", "Gains 1 stack(s) of Tenacity Blessing when Regaining"}}}};
    const nlohmann::json servants = {{"21230", "Witch of the Night"}, {"5330", "Preserver of Eternity"}};
    std::vector<std::string> pactNotes;
    const nlohmann::json pacts = gamelog::importPacts(pactLog, pactIds, data.fates, servants, pactNotes);
    nlohmann::json witchBefore = {{"name", "Witch of the Night"}, {"kind", "pact"}, {"level", 5}, {"fates", nlohmann::json::object()}};
    witchBefore["fates"]["0"] = {{"name", "Micro Fate: Block Ratio"}, {"values", {2.5}}};
    nlohmann::json pactBuild = nlohmann::json::object();
    // The build's order differs from the page's (as the owner's does): Witch is matched by name.
    pactBuild["pactspirits"] = nlohmann::json::array(
        {{{"name", "Dreamweaver"}, {"kind", "pact"}, {"level", 6}, {"fates", nlohmann::json::object()}},
         witchBefore,
         {{"name", ""}, {"kind", "custom"}, {"lines", nlohmann::json::array()}}});
    gamelog::applyPacts(pactBuild, pacts);
    std::cout << "    imported Pact page: " << pactBuild["pactspirits"].dump() << "\n";
    const nlohmann::json& witch = pactBuild["pactspirits"][0];
    const nlohmann::json& preserver = pactBuild["pactspirits"][2];
    check(witch.value("level", 0) == 5 && witch["fates"].size() == 1 && witch["fates"].contains("1") &&
              witch["fates"]["1"].value("name", "") == "Micro Fate: Block Ratio" &&
              witch["fates"]["1"]["values"] == nlohmann::json::array({2.0}) &&
              pactBuild["pactspirits"][1].value("name", "") == "Dreamweaver" &&
              preserver.value("name", "") == "Preserver of Eternity" && preserver.value("level", 0) == 6 &&
              preserver["fates"].contains("8") && preserver["fates"]["8"].value("name", "") == "Kismet: Stone Bear",
          "the game log's Pact page fills the battle Pactspirits and their Fates by area and point");

    // A player's report, 2026-12-30: 2 Medium and 1 Micro. The lines below are the format of the owner's log, not a player's.
    {
        std::string log = "+ContractInfosV2+schemeIndex [7]\n"
                          "|               +pointDatas+1+contractPointId [111]\n"
                          "|               |          | +tattoInfo+BaseId [350900]\n"
                          "|               |          | |         +ExtraContractPoints+1 [CPT_MIDDLE]\n"
                          "|               |          | |         |                   +2 [CPT_SMALL]\n"
                          "|               |          | |         |                   +3 [CPT_MIDDLE]\n"
                          "|               +ContractDatas+1+servantId [2330]\n"
                          "|               |             | +areaId [1]\n";
        std::vector<std::string> notes;
        const nlohmann::json pacts =
            gamelog::importPacts(log, data.itemIds, data.fates, readJson(json / "pactspirit_ids_owner.json")["servants"], notes);
        check(pacts[0]["undetermined"].value("variant", "") == "2 Medium + 1 Micro" && pacts[0]["undetermined"]["slots"].size() == 3,
              "an Undetermined Fate with 2 Medium and 1 Micro slots comes from the log");
    }
    // The owner's newer page (2026-10-28 log): point 11 holds an Undetermined Fate (omniItem 350900) whose
    // ExtraContractPoints name its extra slots, and points 12-16 (tlidb's Destiny Slots) the Fates in them.
    // Dreamweaver (area 1): 2 Medium, Dual Kismets on 112 and 113. Preserver (area 3): 3 Micro, Seal
    // Compensation on 313 and 314; 315 is not listed (the log's cut), so the build's Fate there stays.
    const std::string destinyLog =
        "+ContractInfosV2+schemeIndex [7]\n"
        "|               +pointDatas+1+contractPointId [111]\n"
        "|               |          | +selectContract [2]\n"
        "|               |          | +tattoInfo+BaseId [350900]\n"
        "|               |          | |         +ExtraContractPoints+1 [CPT_MIDDLE]\n"
        "|               |          | |         |                   +2 [CPT_MIDDLE]\n"
        "|               |          +2+contractPointId [112]\n"
        "|               |          | +pointType [CPT_MIDDLE]\n"
        "|               |          | +tattoInfo+BaseAffix+1+Id [100350749]\n"
        "|               |          +3+contractPointId [113]\n"
        "|               |          | +pointType [CPT_MIDDLE]\n"
        "|               |          | +tattoInfo+BaseAffix+1+Id [100350744]\n"
        "|               |          +4+contractPointId [311]\n"
        "|               |          | +tattoInfo+BaseId [350900]\n"
        "|               |          | |         +ExtraContractPoints+1 [CPT_SMALL]\n"
        "|               |          | |         |                   +2 [CPT_SMALL]\n"
        "|               |          | |         |                   +3 [CPT_SMALL]\n"
        "|               |          +5+contractPointId [313]\n"
        "|               |          | +pointType [CPT_SMALL]\n"
        "|               |          | +tattoInfo+BaseAffix+1+Id [100350104]\n"
        "|               |          | |         |         | +DynArgs+1 [3.0]\n"
        "|               |          +6+contractPointId [312]\n"
        "|               |          | +pointType [CPT_SMALL]\n"
        "|               |          | +tattoInfo+BaseAffix+1+Id [100350104]\n"
        "|               |          | |         |         | +DynArgs+1 [2.0]\n"
        "|               +ContractDatas+1+servantId [2330]\n"
        "|               |             | +areaId [1]\n"
        "|               |             +2+servantId [5330]\n"
        "|               |             | +areaId [3]\n"
        "+ServantInfos+servantData+1+starLevel [3]\n"
        "|            |           | +servantId [2330]\n";
    std::vector<std::string> destinyNotes;
    const nlohmann::json destinyPacts =
        gamelog::importPacts(destinyLog, data.itemIds, data.fates, readJson(json / "pactspirit_ids_owner.json")["servants"], destinyNotes);
    nlohmann::json keptSlot = {{"name", "Micro Fate: Aura Effect"}, {"values", {3.0}}};
    nlohmann::json destinyBuild = {{"pactspirits", nlohmann::json::array(
        {{{"name", "Preserver of Eternity"}, {"kind", "pact"}, {"level", 6}, {"fates", nlohmann::json::object()},
          {"undetermined", {{"variant", "3 Micro"}, {"slots", {nullptr, nullptr, keptSlot}}}}}})}};
    gamelog::applyPacts(destinyBuild, destinyPacts);
    for (const auto& n : destinyNotes) std::cout << "    destiny note: " << n << "\n";
    std::cout << "    imported Undetermined Fates: " << destinyBuild["pactspirits"].dump() << "\n";
    const nlohmann::json& dream = destinyBuild["pactspirits"][0];
    const nlohmann::json& keeper = destinyBuild["pactspirits"][2];
    const nlohmann::json dreamSlots = dream.value("undetermined", nlohmann::json::object()).value("slots", nlohmann::json::array());
    const nlohmann::json keeperSlots = keeper.value("undetermined", nlohmann::json::object()).value("slots", nlohmann::json::array());
    check(dream["undetermined"].value("variant", "") == "2 Medium" && dreamSlots.size() == 2 &&
              dreamSlots[0].value("name", "") == "Dual Kismet: Bird in a Pond" &&
              dreamSlots[1].value("name", "") == "Dual Kismet: Unholy Grail",
          "an Undetermined Fate's variant and its Destiny slot Fates come from the log");
    check(keeper["undetermined"].value("variant", "") == "3 Micro" && keeperSlots.size() == 3 &&
              keeperSlots[0].value("name", "") == "Micro Fate: Seal Compensation" && keeperSlots[0]["values"] == nlohmann::json::array({2.0}) &&
              keeperSlots[1]["values"] == nlohmann::json::array({3.0}) && keeperSlots[2] == keptSlot && destinyNotes.empty(),
          "a Destiny slot the log did not list keeps the build's Fate");
    check(dream.value("level", 0) == 4 && keeper.value("level", 0) == 6,
          "a Pactspirit's level is its star level + 1 from the log's Pactspirit list; one the list leaves out keeps the build's");
}

// Slates (owner's board, 2026-10-26): Index = 10 * (column + 1) + (row + 1) of the anchor, Direction quarter
// turns clockwise. Fallen Starlight at 31 turned once lies across columns 3-4 of row 1; the Nether King slate
// (Judgment) has its Source at 25 (column 2, row 5).
void checkSlateImport(const Selftest& self, const nlohmann::json& boards) {
    const CraftData& data = self.data;
    const std::filesystem::path& json = self.json;
    const std::string slateLog =
        "+bag+1+PageId [-4]\n"
        "|   | +Item+UniqueItmId [1003]\n"
        "|   | |    +ShapeId [2020]\n"
        "|   | |    +Direction [1]\n"
        "|   | |    +Level [86]\n"
        "|   | +Index [31]\n"
        "|   +2+PageId [-4]\n"
        "|   | +Item+BaseId [394004]\n"
        "|   | |    +talentSlotList+1+talentId [92100014]\n"
        "|   | +Index [25]\n"
        "|   +3+PageId [-4]\n"
        "|   | +Item+UniqueItmId [1001]\n"
        "|   | |    +ShapeId [2010]\n"
        "|   | |    +InfluenceId [1003]\n"
        "|   | +Index [64]\n";
    std::vector<std::string> slateNotes;
    const nlohmann::json slates = gamelog::importSlates(slateLog, boards, {{"slate_talents", {{"92100014", "+1 to All Skills' Levels"}}}}, data.slates,
                                                        nlohmann::json::array(), slateNotes);
    std::cout << "    imported slates: " << slates.dump() << "\n";
    check(slates.size() == 3 && slates[0].value("shape", "") == "Fallen Starlight" && slates[0].value("rotation", 0) % 2 == 1 &&
              slates[0]["cell"] == nlohmann::json::array({2, 0}) && slates[0].value("name", "") == "Fallen Starlight (Lv86)" &&
              slates[1].value("kind", "") == "netherking" && slates[1]["cell"] == nlohmann::json::array({1, 4}) &&
              slates[1]["branded"] == nlohmann::json::array({"+1 to All Skills' Levels"}) &&
              slates[1].value("divinity", "") == "Judgment" && slates[1].value("rotation", -1) == 0 &&
              slates[2].value("slate", "") == "Sparks of Moth Fire" && slates[2].value("side", "") == "Down" &&
              slates[2]["cell"] == nlohmann::json::array({5, 3}),
          "game-log slates land on their board cells, turned as the log says (Sparks' InfluenceId 1003: down)");
    // The alpha tester's board (owner's copy, 2026-10-28): S shapes 1012 and 1020, and A Corner of Divinity.
    const std::string testerLog =
        "+bag+1+PageId [-4]\n"
        "|   | +Item+ShapeId [1012]\n"
        "|   | |    +BaseTalentList+1 [34050500]\n"
        "|   | |    +Direction [1]\n"
        "|   | +Index [46]\n"
        "|   +2+PageId [-4]\n"
        "|   | +Item+ShapeId [1020]\n"
        "|   | |    +BaseTalentList+1 [21070200]\n"
        "|   | |    +Direction [1]\n"
        "|   | +Index [41]\n"
        "|   +3+PageId [-4]\n"
        "|   | +Item+UniqueItmId [1005]\n"
        "|   | |    +ShapeId [2030]\n"
        "|   | |    +BaseTalentList+1 [24050500]\n"
        "|   | |    +Direction [3]\n"
        "|   | +Index [35]\n";
    std::vector<std::string> testerNotes;
    const nlohmann::json tester = gamelog::importSlates(testerLog, boards, nlohmann::json::object(), data.slates, nlohmann::json::array(), testerNotes);
    std::cout << "    imported tester slates: " << tester.dump() << "\n";
    auto covers = [](const nlohmann::json& s) {
        const auto cells = SlateEditor::shapeCells(s.value("shape", ""), s.value("rotation", 0), {s["cell"][0].get<int>(), s["cell"][1].get<int>()},
                                                   s.value("flip", false));
        return std::set<std::pair<int, int>>(cells.begin(), cells.end());
    };
    using Cells = std::set<std::pair<int, int>>;
    check(tester.size() == 3 && covers(tester[0]) == Cells{{3, 4}, {4, 4}, {2, 5}, {3, 5}} &&
              covers(tester[1]) == Cells{{2, 0}, {3, 0}, {3, 1}, {4, 1}} &&
              tester[2].value("slate", "") == "A Corner of Divinity" && covers(tester[2]) == Cells{{2, 3}, {1, 4}, {2, 4}},
          "game-log S slates (1012, 1020) and A Corner of Divinity (2030) cover the tester's board cells");
    // The owner's test board (2026-10-28): a Box (1052) and two Ts (1062 turned twice, 1060 three times).
    const std::string boxLog =
        "+bag+1+PageId [-4]\n"
        "|   | +Item+ShapeId [1062]\n"
        "|   | |    +BaseTalentList+1 [34050500]\n"
        "|   | |    +talentSlotList+1+talentId [30070400]\n"
        "|   | |    +Direction [2]\n"
        "|   | +Index [35]\n"
        "|   +2+PageId [-4]\n"
        "|   | +Item+ShapeId [1052]\n"
        "|   | |    +BaseTalentList+1 [33020300]\n"
        "|   | +Index [31]\n"
        "|   +3+PageId [-4]\n"
        "|   | +Item+ShapeId [1060]\n"
        "|   | |    +BaseTalentList+1 [21070200]\n"
        "|   | |    +Direction [3]\n"
        "|   | +Index [53]\n";
    std::vector<std::string> boxNotes;
    const nlohmann::json boxes = gamelog::importSlates(boxLog, boards, nlohmann::json::object(), data.slates, nlohmann::json::array(), boxNotes);
    check(boxes.size() == 3 && covers(boxes[0]) == Cells{{2, 3}, {1, 4}, {2, 4}, {3, 4}} &&
              covers(boxes[1]) == Cells{{2, 0}, {3, 0}, {2, 1}, {3, 1}} &&
              covers(boxes[2]) == Cells{{4, 1}, {4, 2}, {4, 3}, {5, 2}},
          "game-log T (1060, 1062) and Box (1052) slates cover the owner's test board cells");
    check(boxes.size() == 3 && boxes[0]["fixed"] == nlohmann::json::array({"Inflicts Cold Infiltration when dealing damage to "
                                                                          "Frostbitten enemies(Max Active Divinity: 1)"}) &&
              boxes[0]["branded"] == nlohmann::json::array({"+1 to Max Focus Blessing Stacks(Max Active Divinity: 1)"}),
          "game-log god slate talents read as the slate pools write them (Max Active Divinity)");
    // The owner's second test board (2026-10-28): two 1040 slates turned once and three times.
    const std::string lLog =
        "+bag+1+PageId [-4]\n"
        "|   | +Item+ShapeId [1040]\n"
        "|   | |    +BaseTalentList+1 [20070200]\n"
        "|   | |    +Direction [1]\n"
        "|   | +Index [36]\n"
        "|   +2+PageId [-4]\n"
        "|   | +Item+ShapeId [1040]\n"
        "|   | |    +BaseTalentList+1 [21070200]\n"
        "|   | |    +Direction [3]\n"
        "|   | +Index [41]\n";
    std::vector<std::string> lNotes;
    const nlohmann::json ls = gamelog::importSlates(lLog, boards, nlohmann::json::object(), data.slates, nlohmann::json::array(), lNotes);
    check(ls.size() == 2 && covers(ls[0]) == Cells{{2, 3}, {2, 4}, {2, 5}, {3, 5}} &&
              covers(ls[1]) == Cells{{2, 0}, {3, 0}, {3, 1}, {3, 2}},
          "game-log L slates (1040) turned once and three times cover the owner's second test board");
    // The owner's third test board (2026-10-28): a legacy God of Machines slate (six-digit ids), and Space Rift
    // (InfluenceId 7001: copies from the left) down column 4.
    const std::string riftLog =
        "+bag+1+PageId [-4]\n"
        "|   | +Item+ShapeId [1014]\n"
        "|   | |    +BaseTalentList+1 [610701]\n"
        "|   | |    |              +2 [620903]\n"
        "|   | |    +Direction [1]\n"
        "|   | +Index [24]\n"
        "|   +2+PageId [-4]\n"
        "|   | +Item+ShapeId [2080]\n"
        "|   | |    +UniqueItmId [1009]\n"
        "|   | |    +InfluenceId [7001]\n"
        "|   | +Index [44]\n";
    std::vector<std::string> riftNotes;
    const nlohmann::json rift = gamelog::importSlates(riftLog, boards, nlohmann::json::object(), data.slates, nlohmann::json::array(), riftNotes);
    check(rift.size() == 1 && rift[0].value("slate", "") == "Space Rift" && rift[0].value("side", "") == "RiftLeft" &&
              covers(rift[0]) == Cells{{3, 0}, {3, 1}, {3, 2}, {3, 3}, {3, 4}, {3, 5}},
          "game-log Space Rift fills its column and copies from the left (7001); a legacy slate is left out");
    // The owner's Contamination (2026-10-28): BaseId 394005, InfluenceId 11001, Source at column 4, row 4, and
    // Brands that are talent-board ids.
    const std::string contaminationLog =
        "+bag+1+PageId [-4]\n"
        "|   | +Item+talentSlotList+1+talentId [42050200]\n"
        "|   | |    |              +2+talentId [40030400]\n"
        "|   | |    |              +3+talentId [43040500]\n"
        "|   | |    +BaseTalentList+1 [90000205]\n"
        "|   | |    +InfluenceId [11001]\n"
        "|   | |    +BaseId [394005]\n"
        "|   | +Index [44]\n";
    std::vector<std::string> contaminationNotes;
    const nlohmann::json contamination =
        gamelog::importSlates(contaminationLog, boards, readJson(json / "item_ids.json"), data.slates, nlohmann::json::array(),
                              contaminationNotes);
    check(contamination.size() == 1 && contamination[0].value("divinity", "") == "Contamination" &&
              contamination[0]["cell"] == nlohmann::json::array({3, 3}) &&
              contamination[0]["fixed"] == nlohmann::json::array({"Immune to both Blinding and Weaken"}) &&
              contamination[0]["branded"].size() == 3 &&
              contamination[0]["branded"][0].get<std::string>().find("Strength") != std::string::npos,
          "a game-log Contamination slate (BaseId 394005) keeps its Source cell and its talent-board Brands");
    // The owner's Banishment (2026-10-28): BaseId 394006, InfluenceId 12009, Source at column 4, row 6.
    const std::string banishmentLog =
        "+bag+1+PageId [-4]\n"
        "|   | +Item+talentSlotList+1+talentId [43040500]\n"
        "|   | |    +BaseTalentList+1 [90000063]\n"
        "|   | |    +InfluenceId [12009]\n"
        "|   | |    +BaseId [394006]\n"
        "|   | +Index [46]\n";
    std::vector<std::string> banishmentNotes;
    const nlohmann::json banishment =
        gamelog::importSlates(banishmentLog, boards, readJson(json / "item_ids.json"), data.slates, nlohmann::json::array(),
                              banishmentNotes);
    check(banishment.size() == 1 && banishment[0].value("divinity", "") == "Banishment" &&
              banishment[0].value("effect", "") == "Tangle" && banishment[0]["cell"] == nlohmann::json::array({3, 5}) &&
              banishment[0].value("rotation", -1) == 0,
          "a game-log Banishment slate (BaseId 394006) reads its effect from InfluenceId 12009 and turns with its anchor");
    // The owner's Residence of Stars (2026-10-28): unique 1011, shape 2101, anchor at column 4, row 4.
    const std::string residenceLog =
        "+bag+1+PageId [-4]\n"
        "|   | +Item+ShapeId [2101]\n"
        "|   | |    +UniqueItmId [1011]\n"
        "|   | |    +InfluenceId [8001]\n"
        "|   | +Index [44]\n";
    std::vector<std::string> residenceNotes;
    const nlohmann::json residence =
        gamelog::importSlates(residenceLog, boards, nlohmann::json::object(), data.slates, nlohmann::json::array(), residenceNotes);
    check(residence.size() == 1 && residence[0].value("slate", "") == "Residence of Stars" &&
              residence[0].value("side", "") == "Residence" &&
              covers(residence[0]) == Cells{{2, 1}, {2, 2}, {3, 2}, {4, 2}, {1, 3}, {2, 3}, {3, 3}, {3, 4}},
          "a game-log Residence of Stars covers the owner's test board cells");
    // The owner's other Residence of Stars: shape 2100, the mirror image, anchor at column 3, row 4.
    std::vector<std::string> mirroredNotes;
    const nlohmann::json mirrored = gamelog::importSlates(
        "+bag+1+PageId [-4]\n|   | +Item+ShapeId [2100]\n|   | |    +UniqueItmId [1011]\n|   | +Index [34]\n", boards,
        nlohmann::json::object(), data.slates, nlohmann::json::array(), mirroredNotes);
    check(mirrored.size() == 1 && covers(mirrored[0]) == Cells{{3, 1}, {1, 2}, {2, 2}, {3, 2}, {2, 3}, {3, 3}, {4, 3}, {2, 4}},
          "a game-log Residence of Stars with shape 2100 is the mirror image");
}

// Talents (Goddess of Knowledge: x 3, y 1 is column 0, row 2; core 1200 is the second 12-point core), the
// trait tree from its node ids, and a level 50 Origin memory (trait level 3).
// Skills come from the per-omniItem login lines; a support's level from its record in a dump.
// An import keeps what it replaces (owner, 2027-01-02): slates and Hero Memories stay in their inventories, other loadouts keep
// theirs, and the same character imported again adds nothing.
void checkSlatesKept(const Selftest& self, const nlohmann::json& boards) {
    const std::string log =
        "|   +1+PageId [-4]\n"
        "|   | +Item+ShapeId [1012]\n"
        "|   | |    +BaseTalentList+1 [21070200]\n"
        "|   | |    +Direction [1]\n"
        "|   | +Index [35]\n"
        "|   +2+PageId [-4]\n"
        "|   | +Item+UniqueItmId [1001]\n"
        "|   | |    +ShapeId [2010]\n"
        "|   | |    +InfluenceId [1003]\n"
        "|   | +Index [64]\n";
    std::vector<std::string> notes;
    const auto import = [&](nlohmann::json& build) {
        const nlohmann::json before = build.value("slates", nlohmann::json::array());
        build["slates"] = gamelog::keepSlates(before, gamelog::importSlates(log, boards, nlohmann::json::object(), self.data.slates, before, notes));
        SlateEditor tab(self.data.slates);
        tab.setBuild(&build);
    };
    const auto onBoard = [](const nlohmann::json& build) {
        return std::count_if(build["slates"].begin(), build["slates"].end(), [](const nlohmann::json& s) { return s.contains("cell"); });
    };
    nlohmann::json build = {{"slates", {{{"name", "Mine"}, {"kind", "custom"}, {"shape", "Box"}, {"cell", {2, 2}}, {"lines", {"+1% damage"}}, {"uid", 7}},
                                        {{"name", "Spare"}, {"kind", "custom"}, {"shape", "L"}, {"lines", {"+2% damage"}}, {"uid", 8}}}}};
    import(build);
    check(build["slates"].size() == 4 && onBoard(build) == 2 && build["slates"][2].value("uid", 0) == 7 && !build["slates"][2].contains("cell") &&
              build["slates"][2]["lines"] == nlohmann::json{"+1% damage"} && build["slates"][3].value("uid", 0) == 8,
          "an import puts the slates it replaces in the slate inventory, and leaves the ones there");
    build["slates"][0]["uid"] = 9;
    build["slates"][0]["name"] = "My S slate";
    import(build);
    check(build["slates"].size() == 4 && onBoard(build) == 2 && build["slates"][0].value("uid", 0) == 9 && build["slates"][0].value("name", "") == "My S slate",
          "the same board imported again adds no slates, and they keep their names and loadouts");
    for (auto& s : build["slates"]) s.erase("cell");
    import(build);
    check(build["slates"].size() == 4 && onBoard(build) == 2, "slates that were in the inventory go back on the board, not in twice");
}

void checkMemoriesKept(const Selftest& self, const nlohmann::json& skillJson, const nlohmann::json& boards) {
    const auto log = [](const std::string& level) {
        return "+reminiscenceOverView+reminiscence+3+index [3]\n"
               "|                    |            | +detail+ReminiscenceLevel [" + level + "]\n"
               "|                    |            | |      +RareValue [5]\n"
               "|                    |            | |      +BaseAffix+1+Id [402155900]\n"
               "|                    |            | |      |         | +DynArgs+1 [128.0]\n";
    };
    const nlohmann::json ids = {{"memories", {{"402155900", "+128% Critical Strike Rating"}}}};
    HeroEditor hero(self.game.traits, self.data.crafting);
    nlohmann::json build = nlohmann::json::object();
    const auto import = [&](const std::string& level) {
        const long long firstNew = tob::nextItemId(build, "memory_inventory");
        gamelog::applyCharacter(build, gamelog::importCharacter(log(level), skillJson, boards, readJson(self.json / "hero_traits.json"), ids));
        hero.setBuild(&build);
        hero.refreshMemoryLines();
        hero.dropCopies(firstNew);
        return build["memory_equipped"].value("Progress", 0LL);
    };
    const long long first = import("50");
    const nlohmann::json was = build["memory_inventory"];
    const long long again = import("50");
    check(was.size() == 1 && first > 0 && again == first && build["memory_inventory"] == was, "the same memory imported again adds none");
    const long long other = import("40");
    check(build["memory_inventory"].size() == 2 && other != first && build["memory_inventory"][0] == was[0],
          "an import keeps the Hero Memory it replaces in the inventory, as it was");
    check(import("50") == first && build["memory_inventory"].size() == 2, "a memory that was in the inventory is worn from there, not put in twice");
}

void checkGearKept(const Selftest& self) {
    const auto log = [](const std::string& ring2Roll, bool both) {
        const auto ring = [](const std::string& at, const std::string& roll, const std::string& index) {
            return "|   +equip+" + at + "+PageId [-1]\n"
                   "|   |     | +Item+Level [100]\n"
                   "|   |     | |    +BaseId [4654]\n"
                   "|   |     | |    +Prefix+1+Id [104210000]\n"
                   "|   |     | |    |      | +DynArgs+1 [" + roll + "]\n"
                   "|   |     | +Index [" + index + "]\n";
        };
        return ring("1", "223.0", "6") + (both ? ring("2", ring2Roll, "7") : std::string());
    };
    GearEditor tab(self.data);
    nlohmann::json build = nlohmann::json::object();
    tab.setBuild(&build);
    const auto import = [&](const std::string& text, int energy) {
        std::vector<std::pair<std::string, nlohmann::json>> items;
        for (const auto& i : gamelog::importGear(gamelog::wornItems(text), self.data, self.data.itemIds))
            if (!i.craft.is_null()) items.push_back({i.slot, i.craft});
        tab.importItems(items, std::vector<int>(items.size(), energy));
    };
    import(log("223.0", true), 0);
    const nlohmann::json worn = build["equipped"];
    std::cout << "    kept gear: " << build["inventory"].dump() << " worn " << worn.dump() << "\n";
    check(build["inventory"].size() == 2 && worn.size() == 2 && build["items"].size() == 2, "two worn rings that are alike are imported as two");
    build["inventory"][0]["name"] = "My ring";
    import(log("223.0", true), 20);
    check(build["inventory"].size() == 2 && build["equipped"] == worn && build["inventory"][0].value("name", "") == "My ring" &&
              build["inventory"][0].value("energy", 0) == 20,
          "the same gear imported again adds no items, keeps their names and gives one without Energy the log's");
    import(log("221.0", true), 20);
    check(build["inventory"].size() == 3 && build["equipped"].size() == 2 && build["items"].size() == 2, "an item with another roll is a new one; the one it replaces stays");
    import(log("223.0", true), 20);
    check(build["inventory"].size() == 3 && build["equipped"] == worn, "gear that was in the inventory is worn from there, not put in twice");
    import(log("223.0", true), 21);
    check(build["inventory"].size() == 5, "an item with another Energy is another item");
    build = nlohmann::json::object();
    tab.setBuild(&build);
    import(log("223.0", false), 0);
    const std::string slot = build["equipped"].begin().key(), other = slot == "Ring 1" ? "Ring 2" : "Ring 1";
    build["equipped"] = {{other, build["inventory"][0]["id"]}};
    import(log("223.0", false), 0);
    check(build["inventory"].size() == 2 && build["equipped"].size() == 2 && build["items"].size() == 2, "an item worn in a slot the import leaves alone stays there");
}

void checkGameLogCharacter(const Selftest& self) {
    const CraftData& data = self.data;
    const tob::GameData& game = self.game;
    const std::filesystem::path& json = self.json;
    const std::string charLog =
        "[2026.10.26] TLLua: Display: [Game] ItemChange@ Add Id=7349_aa BagNum=1 in PageId=-6 SlotId=1\n"
        "[2026.10.26] TLLua: Display: [Game] ItemChange@ Add Id=7416_bb BagNum=1 in PageId=-6 SlotId=101\n"
        "[2026.10.26] TLLua: Display: [Game] ItemChange@ Add Id=8315_cc BagNum=1 in PageId=-6 SlotId=1013\n"
        "[2026.10.26] TLLua: Display: [Game] ItemChange@ Add Id=8118_dd BagNum=1 in PageId=-6 SlotId=103\n"
        "[2026.10.26] TLLua: Display: [Game] ItemChange@ Add Id=8000_ee BagNum=1 in PageId=-6 SlotId=104\n"
        "+dressSkillItems+1+Item+Level [6]\n"
        "|               | |    +BaseId [7416]\n"
        "|               | |    +Id [7416_bb]\n"
        "|               +2+Item+Level [5]\n"
        "|               | |    +BaseId [8118]\n"
        "|               | |    +Id [8118_dd]\n"
        "|               | |    +Prefix+1+Id [771033160]\n"
        "|               | |    |      | +DynArgs+1 [30.0]\n"
        "|               +3+Item+Level [20]\n"
        "|               | |    +BaseId [8000]\n"
        "|               | |    +Id [8000_ee]\n"
        "|               | |    +Prefix+1+Id [771000002]\n"
        "|               | |    |      | +DynArgs+1 [6.0]\n"
        "|               | |    |      +2+Id [771000020]\n"
        "|               | |    |      | +DynArgs+1 [25.0]\n"
        "+player+GeniusCareerId+1 [3]\n"
        "+geniusInfos+info+1+geniusCareerId [3]\n"
        "|           |    | +geniusList+1+geniusId [30010300]\n"
        "|           |    | |          | +point [3]\n"
        "|           |    | |          | +position+x [3]\n"
        "|           |    | |          | |        +y [1]\n"
        "|           |    | +bonusGeniusInfo+1+key [0]\n"
        "|           |    |                 | +value+geniusId [30001200]\n"
        "+heroCharacterv3OverView+treeActivatedNodes+1+node_id [1320001]\n"
        "|                       |                  +2+node_id [1320013]\n"
        "|                       |                  | +matched_slot [1]\n"
        "|                       +reminiscenceOverView+reminiscence+1+index [1]\n"
        "|                       |                    |            | +detail+ReminiscenceLevel [50]\n"
        "|                       |                    |            | |      +RareValue [5]\n"
        "|                       |                    |            | |      +BaseId [71001]\n"
        "|                       |                    |            | |      +BaseAttrAffix+1+Id [403103501]\n"
        "|                       |                    |            | |      |             | +DynArgs+1 [110.0]\n"
        "|                       |                    |            | |      +BaseAffix+1+Id [402172801]\n"
        "|                       |                    |            | |      |         | +DynArgs+1 [21.0]\n"
        "|                       |                    |            | |      |         +2+Id [402152003]\n"
        "|                       |                    |            | |      |         | +DynArgs+1 [16.0]\n"
        "|                       |                    |            | |      +Suffix+1+Id [402157701]\n"
        "|                       |                    |            | |      |      | +DynArgs+1 [40.0]\n"
        "|                       |                    |            | |      |      +2+Id [402167500]\n"
        "|                       |                    |            | |      |      | +DynArgs+1 [26.0]\n"
        "+playerData+HeroPurchaseId [8003]\n"
        "|          +Level [97]\n"
        "|          +HeroId [1300]\n";
    const nlohmann::json boards = readJson(json / "talent_boards.json");
    // Frost Barb's tier table as tlidb's page shows it (scraper `canvas`); the card text shows T1.
    nlohmann::json skillJson = readJson(json / "skills.json");
    const std::string barb = "Homing Frost Bolt: Frost Barb (Magnificent)";
    const std::string barbLine = "% additional damage for the supported skill when having at least 6 unfired Frost Bolt(s)";
    skillJson[barb]["tiers"] = {{{"tier", "2"}, {"lines", {"+(19\xE2\x80\x93" "21)" + barbLine}}},
                                {{"tier", "1"}, {"lines", {"+(23\xE2\x80\x93" "25)" + barbLine}}},
                                {{"tier", "0"}, {"lines", {"+(27\xE2\x80\x93" "31)" + barbLine}}}};
    // Memory affix texts as tlidb's Hero Memories page gives them; 402167500 is left out to stand for an id the page
    // lacks.
    const nlohmann::json memoryIds = {{"memories",
                                       {{"402172801", "+(15\xE2\x80\x93" "21)% Spell Block Chance"},
                                        {"402152003", "+16% Projectile Speed"},
                                        {"402157701", "+40% Projectile Speed"}}}};
    const auto character = gamelog::importCharacter(charLog, skillJson, boards, readJson(json / "hero_traits.json"), memoryIds);
    nlohmann::json charBuild = nlohmann::json::object();
    const auto charNotes = gamelog::applyCharacter(charBuild, character);
    std::cout << "    imported character: " << charBuild.dump() << "\n";
    check(charBuild.value("character_level", 0) == 97, "a game-log character level is read from the player record");
    checkTalentImport(self, skillJson, boards);
    // Two sheets: the imported hero's (8003), then another character's (18001) after a switch.
    const std::string sheetLog =
        "[x][0]TLLua: Display: [Game] UIModelShowCfgMgr:GetHeroShowResourceInfo HeroPurchaseId ==  8003\n"
        "[x][1]TLLua: Display: [Game] RoleAttrMgr@Attri.Id  Damage Bonus  20212\r\n"
        "[x][1]TLLua: Display: [Game] RoleAttrMgr@[1] = 534.1\r\n"
        "[x][1]TLLua: Display: [Game] RoleAttrMgr@Attri.Id  Total Spell Damage  11800\n"
        "[x][1]TLLua: Display: [Game] RoleAttrMgr@[1] = 29254344.623913, [2] = 32362618.740204\n"
        "[x][2]TLLua: Display: [Game] UIModelShowCfgMgr:GetHeroShowResourceInfo HeroPurchaseId ==  18001\n"
        "[x][2]TLLua: Display: [Game] RoleAttrMgr@Attri.Id  Damage Bonus  20212\n"
        "[x][2]TLLua: Display: [Game] RoleAttrMgr@[1] = 435.0\n";
    const auto sheet = gamelog::gameSheet(sheetLog, 8003), anySheet = gamelog::gameSheet(sheetLog, 0);
    check(character.heroId == 8003 && sheet.size() == 2 && sheet[0].name == "Damage Bonus" &&
              sheet[0].values == std::vector<double>{534.1} && sheet[1].values.size() == 2 && sheet[1].values[1] > 3.2e7 &&
              anySheet.size() == 1 && anySheet[0].values == std::vector<double>{435.0},
          "the game's logged character sheet is read, the last one of the imported character's hero");
    const nlohmann::json origin = charBuild["hero_memories"][0].value("memory", nlohmann::json());
    check(origin.value("rarity", -1) == 4 && origin.value("level", 0) == 50 && origin.value("base", -1) == 2 &&
              origin["fixed"] == nlohmann::json::array({{{"family", "+#% Spell Block Chance"}, {"tier", "1"}, {"values", {21.0}}},
                                                        {{"family", "+#% Projectile Speed"}, {"tier", "3"}, {"values", nlohmann::json::array()}}}) &&
              origin["random"].size() == 1 && origin["random"][0].value("family", "") == "+#% Projectile Speed" &&
              std::any_of(charNotes.begin(), charNotes.end(), [](const std::string& n) { return n.find("402167500") != std::string::npos; }),
          "a game-log Hero Memory is read with rarity, level, base stat and affix tiers; an unknown affix is flagged");
    {
        HeroEditor memoryHero(game.traits, data.crafting);
        memoryHero.setBuild(&charBuild);
        memoryHero.refreshMemoryLines();
        const auto lines = charBuild["hero_memories"][0].value("lines", nlohmann::json::array());
        std::cout << "    imported memory lines: " << lines.dump() << "\n";
        check(std::find(lines.begin(), lines.end(), "+110 Intelligence") != lines.end() &&
                  std::find(lines.begin(), lines.end(), "+21% Spell Block Chance") != lines.end() &&
                  std::find(lines.begin(), lines.end(), "+40% Projectile Speed") != lines.end(),
              "an imported Hero Memory gets its lines from the Hero tab");
    }
    checkMemoryImport(self, skillJson, boards);
    checkMemoriesKept(self, skillJson, boards);
    checkPactImport(self);
    checkSlateImport(self, boards);
    checkSlatesKept(self, boards);
    checkGearKept(self);
    checkCoreMutations(data.prisms);
    check(charBuild["talents"].size() == 1 && charBuild["talents"][0]["board"] == "Goddess_of_Knowledge" &&
              charBuild["talents"][0]["nodes"] == nlohmann::json::array({nlohmann::json::array({0, 2, 3})}) &&
              charBuild["talents"][0]["core"] == nlohmann::json::array({"Insight"}),
          "a game-log talent page is read with its board, talents and core");
    check(charBuild["traits"].value("tree", "") == "The_Ultimate_One" && charBuild["traits"]["picks"][0] == "I Meet the Selves" &&
              charBuild["hero_memories"][0].value("trait_level_bonus", 0) == 3,
          "game-log hero traits fill the memory slot they match, at the memory's trait level");
    check(charBuild["skills"]["main"] == "Homing Frost Bolt" &&
              charBuild["skills"]["active"][0]["supports"][0].value("name", "") == "Extended Duration" &&
              charBuild["skills"]["active"][0]["supports"][0].value("level", 0) == 6 &&
              charBuild["skills"]["passive"][2].value("name", "") == "Precise: Steadfast",
          "game-log skills land in their slots, with a level from the dump");
    const nlohmann::json barbEntry = charBuild["skills"]["active"][0]["supports"][2];
    std::cout << "    imported Frost Barb: " << barbEntry.dump() << "\n";
    const auto barbLines = barbEntry.value("lines", nlohmann::json::array());
    check(barbEntry.value("tier", "") == "0" && barbEntry.value("stars", 0) == 5 &&
              std::find(barbLines.begin(), barbLines.end(), "+30" + barbLine) != barbLines.end() &&
              std::find(barbLines.begin(), barbLines.end(),
                        "+2 Penetration(s) for the supported skill when having at least 6 unfired Frost Bolt(s)") != barbLines.end() &&
              barbLines.size() == 2,
          "a game-log canvas support takes its tier from the affix id and its roll inside that tier");
    // The owner's Preparation: trigger T2 (6 s), bonus T0 (25%); no saved bonus to keep, so it is flagged.
    const nlohmann::json prep = charBuild["skills"]["active"][0]["supports"][3];
    std::cout << "    imported medium: " << prep.dump() << "\n";
    check(prep.value("name", "") == "Activation Medium: Preparation" &&
              prep.value("line_tiers", nlohmann::json()) == nlohmann::json::array({"2", "0"}) &&
              prep.value("values", nlohmann::json()) == nlohmann::json::array({6.0, 25.0}) && !prep.contains("_bonus"),
          "a game-log Activation Medium takes each line's own tier and roll");
    // The owner's Perpetual Motion (2026-10-28 log): its trigger line (771002001, T1) has no roll, its bonus
    // (771002022, line 2, T2) rolled 8%. Both are placed, so the rolls are read; line 2 is Duration (owner).
    const std::string motionLog =
        "[2026.10.28] TLLua: Display: [Game] ItemChange@ Add Id=7143_aa BagNum=1 in PageId=-6 SlotId=1\n"
        "[2026.10.28] TLLua: Display: [Game] ItemChange@ Add Id=8002_bb BagNum=1 in PageId=-6 SlotId=101\n"
        "+dressSkillItems+1+Item+Level [20]\n"
        "|               | |    +BaseId [8002]\n"
        "|               | |    +Id [8002_bb]\n"
        "|               | |    +Prefix+1+Id [771002001]\n"
        "|               | |    |      +2+Id [771002022]\n"
        "|               | |    |      | +DynArgs+1 [8.0]\n";
    const auto motion = gamelog::importCharacter(motionLog, skillJson, boards, readJson(json / "hero_traits.json"), memoryIds);
    const nlohmann::json motionEntry = motion.skills.is_object() ? motion.skills["active"][0]["supports"][0] : nlohmann::json();
    std::cout << "    imported Perpetual Motion: " << motionEntry.dump() << "\n";
    check(motionEntry.value("name", "") == "Activation Medium: Perpetual Motion" && !motionEntry.contains("_keep") &&
              motionEntry.value("values", nlohmann::json()) == nlohmann::json::array({8.0}),
          "a medium affix with no roll (Perpetual Motion's trigger line) no longer stops its rolls being read");
    check(motionEntry.value("bonus", "") == "duration" && !motionEntry.contains("_bonus"),
          "a medium's bonus line 2 in its affix id is Duration, so the import does not ask for it");
    // Line 1 (an inventory Preparation, 771000011) reads as Cooldown, with a note until it is checked in game.
    const std::string cooldownLog =
        "[2026.10.28] TLLua: Display: [Game] ItemChange@ Add Id=7143_aa BagNum=1 in PageId=-6 SlotId=1\n"
        "[2026.10.28] TLLua: Display: [Game] ItemChange@ Add Id=8000_cc BagNum=1 in PageId=-6 SlotId=101\n"
        "+dressSkillItems+1+Item+Level [20]\n"
        "|               | |    +BaseId [8000]\n"
        "|               | |    +Id [8000_cc]\n"
        "|               | |    +Prefix+1+Id [771000002]\n"
        "|               | |    |      | +DynArgs+1 [6.0]\n"
        "|               | |    |      +2+Id [771000011]\n"
        "|               | |    |      | +DynArgs+1 [15.0]\n";
    const auto cooldown = gamelog::importCharacter(cooldownLog, skillJson, boards, readJson(json / "hero_traits.json"), memoryIds);
    const nlohmann::json cooldownEntry = cooldown.skills.is_object() ? cooldown.skills["active"][0]["supports"][0] : nlohmann::json();
    for (const auto& n : cooldown.skillNotes) std::cout << "    cooldown note: " << n << "\n";
    check(cooldownEntry.value("bonus", "") == "cooldown" && !cooldownEntry.contains("_cooldown_assumed") &&
              std::any_of(cooldown.skillNotes.begin(), cooldown.skillNotes.end(), [](const std::string& n) { return n.find("read as Cooldown Recovery Speed") != std::string::npos; }),
          "a medium's bonus line 1 reads as Cooldown Recovery Speed, with a note (not yet checked in game)");
    // A log with two characters (the owner's 15:40 log held four): every part reads the last one only, from the
    // login after the other character's last record.
    const std::string twoCharacters =
        "[1] ----Socket SendMessage STT----GetPlayerData@@\n"
        "+player+Level [98]\n"
        "|      +PlayerId [111]\n"
        "|      +HeroPurchaseId [8003]\n"
        "+heroCharacterv3OverView+treeActivatedNodes+1+node_id [1320013]\n"
        "|                       |                  | +matched_slot [1]\n"
        "[2] ----Socket SendMessage STT----GetPlayerData@@\n"
        "+player+Level [99]\n"
        "|      +PlayerId [222]\n"
        "|      +HeroId [1800]\n"
        "|      +HeroPurchaseId [18001]\n"
        "+heroCharacterv3OverView+reminiscenceOverView+reminiscence+1+state [Unlocked]\n"
        "|                       |                    |            | +index [1]\n";
    const std::size_t sageStart = gamelog::lastCharacterStart(twoCharacters);
    check(twoCharacters.compare(sageStart, 3, "[2]") == 0, "the import starts at the last character's first login");
    const std::string sageText = twoCharacters.substr(sageStart);
    const nlohmann::json heroIds = {{"heroes", {{"18001", "Licorice_Note"}, {"8003", "The_Ultimate_One"}}}};
    const auto sage = gamelog::importCharacter(sageText, skillJson, boards, readJson(json / "hero_traits.json"), heroIds);
    nlohmann::json sageBuild = {{"hero", "Spacetime Witness|Youga"}, {"traits", {{"tree", "The_Ultimate_One"}, {"picks", {"I Meet the Selves", "", ""}}}},
                                {"hero_memories", {{{"slot", "Origin"}, {"name", "Memory of Origin"}}, {{"slot", "Discipline"}, {"name", "Memory of Discipline"}}}}};
    const auto sageNotes = gamelog::applyCharacter(sageBuild, sage);
    check(sageBuild["hero_memories"].size() == 1 && sageBuild["hero_memories"][0].value("slot", "") == "Discipline" &&
              !sageNotes.empty() && sageNotes.back().find("no memory equipped") != std::string::npos,
          "an unlocked Hero Memory slot with nothing in it removes the build's memory there, with a note");
    std::cout << "    hero from its id: " << sageBuild["hero"].dump() << " " << sageBuild["traits"].dump() << "\n";
    check(sageBuild.value("hero", "") == "Scent Weaver|Sage" && sageBuild["traits"].value("tree", "") == "Licorice_Note" &&
              sageBuild["traits"]["picks"] == nlohmann::json::array({"", "", ""}),
          "with no picked traits in the log, the hero and its trait tree come from the login's HeroPurchaseId");
    nlohmann::json sameTree = {{"hero", "Scent Weaver|Sage"}, {"traits", {{"tree", "Licorice_Note"}, {"picks", {"Pungent Stimulant Salt", "", ""}}}}};
    gamelog::applyCharacter(sameTree, sage);
    gamelog::Character picksRead;   // a login that has the picked traits
    picksRead.traits = {{"tree", "Charge_Calling"}, {"picks", {"Unstoppable Wave", "", ""}}, {"picks_b", {"", "", ""}}};
    nlohmann::json slotBuild = {{"traits", {{"tree", "Charge_Calling"}, {"picks", {"", "", ""}}, {"skill_slots", {{"Charge Calling", {{"name", "Cooldown Reduction"}}}}}}}};
    gamelog::applyCharacter(slotBuild, picksRead);
    check(slotBuild["traits"]["picks"][0] == "Unstoppable Wave" && slotBuild["traits"]["skill_slots"]["Charge Calling"]["name"] == "Cooldown Reduction",
          "what is in the Trait Skill's slot stays: the log does not say");
    check(sameTree["traits"]["picks"][0] == "Pungent Stimulant Salt", "the build's picks stay when it has the same trait tree");
    {
        // A re-import keeps the Scent Bottle's Ingredients (the log has none), but a Module's affixes come from the log.
        nlohmann::json elixirBefore = {{"skills", {{"active", {{{"name", "Scorpion Stinger Distillate"}, {"ingredients", {"Husk"}}},
                                                         {{"name", "Module: Ratlin Stormer Captain"},
                                                          {"module_affixes", {"Agile Protocol", "Cold Protocol", "Fire Protocol"}},
                                                          {"module_ultimate", true}}}}}}};
        gamelog::Character again;
        again.skills = {{"active", {{{"name", "Scorpion Stinger Distillate"}},
                                    {{"name", "Module: Ratlin Stormer Captain"}, {"module_affix_ids", {772000021, 772000018}}}}},
                        {"passive", nlohmann::json::array()}};
        gamelog::applyCharacter(elixirBefore, again);
        const nlohmann::json& active = elixirBefore["skills"]["active"];
        check(active[0]["ingredients"] == nlohmann::json::array({"Husk"}) && !active[1].contains("module_affixes") &&
                  !active[1].contains("module_ultimate") && active[1].contains("module_affix_ids"),
              "a re-import keeps the Ingredients and takes a Module's affixes from the log, not the old names");
    }
    check(canvasTier(skillJson[barb], nlohmann::json::object({{"name", barb}})) == "1",
          "a canvas support saved before tiers reads as the tier its card text shows (T1)");
}

// Dev hook: TOB_GAMELOG=<UE_game.log> (and TOB_ITEM_IDS=<item_ids.json>, else data's) prints that log's import.
void printGameLog(const Selftest& self, const char* logPath) {
    const CraftData& data = self.data;
    const tob::GameData& game = self.game;
    const std::filesystem::path& json = self.json;
    const std::filesystem::path& dataDir = self.dataDir;
    std::cout << std::unitbuf;   // a crash in the import still shows how far it got
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::ifstream in(logPath, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    text.erase(0, gamelog::lastCharacterStart(text));   // as the app does
    const char* idsPath = env("TOB_ITEM_IDS");
    const nlohmann::json ids = idsPath ? readJson(idsPath) : data.itemIds;
    nlohmann::json logBuild = nlohmann::json::object();
    GearEditor logTab(data);
    logTab.setBuild(&logBuild);
    std::vector<std::pair<std::string, nlohmann::json>> items;
    std::vector<int> energy;
    for (const auto& i : gamelog::importGear(gamelog::wornItems(text), data, ids)) {
        for (const auto& n : i.notes) std::cout << "  note: " << n << "\n";
        if (!i.craft.is_null()) {
            items.push_back({i.slot, i.craft});
            energy.push_back(i.energy);
        }
    }
    logTab.importItems(items, energy);
    for (const auto& it : logBuild["items"]) std::cout << "  " << it.dump() << "\n";
    const nlohmann::json boards = readJson(json / "talent_boards.json");
    const auto character = gamelog::importCharacter(text, readJson(json / "skills.json"), boards, readJson(json / "hero_traits.json"), ids,
                                                    data.prisms);
    std::cout << "  skills: " << character.skills.dump() << "\n";
    for (const auto* list : {&character.skillNotes, &character.talentNotes, &character.heroNotes})
        for (const auto& n : *list) std::cout << "  note: " << n << "\n";
    gamelog::applyCharacter(logBuild, character);
    std::cout << "  talents: " << logBuild["talents"].dump() << "\n  hero: " << logBuild["hero"].dump()
              << "\n  traits: " << logBuild["traits"].dump() << "\n  memories: " << logBuild["hero_memories"].dump() << "\n";
    for (const QString& p : TalentEditor::problems(logBuild, boards)) std::cout << "  talent problem: " << p.toStdString() << "\n";
    for (const auto& t : logBuild["talents"])
        if (t.contains("prism")) std::cout << "  prism on " << t.value("board", "") << ": " << t["prism"].dump() << "\n";
    // The game's sheet beside the engine's rows of the owner's build, by name.
    {
        std::map<std::string, std::vector<double>> gameRows;
        for (const auto& s : gamelog::gameSheet(text, character.heroId)) gameRows.try_emplace(QString::fromStdString(s.name).toLower().toStdString(), s.values);
        const auto r = tob::calculateMainSkillDps(tob::loadBuild(game, readJson(dataDir / "builds" / "youga_ultimate_one.json")));
        int matched = 0;
        for (const auto& s : r.sheet) {
            const auto g = gameRows.find(QString::fromStdString(s.name).toLower().toStdString());
            std::cout << "  sheet " << s.group << " / " << s.name << ": " << s.value;
            if (g != gameRows.end()) {
                ++matched;
                std::cout << "   game " << nlohmann::json(g->second).dump();
            }
            std::cout << "\n";
        }
        std::printf("  sheet rows with a game value: %d of %zu (the game logs %zu stats)\n", matched, r.sheet.size(), gameRows.size());
    }
    // The same character over the owner's saved build: what changes, and the DPS before and after.
    nlohmann::json own = readJson(dataDir / "builds" / "youga_ultimate_one.json");
    const double ownBefore = tob::buildDps(game, own);
    for (const auto& n : gamelog::applyCharacter(own, character)) std::cout << "  left (own build): " << n << "\n";
    // As the app does next: the Hero tab writes the trait nodes, then the trait's Clockwork Core is placed.
    HeroEditor ownHero(game.traits, data.crafting);
    ownHero.setBuild(&own);
    ownHero.refreshMemoryLines();
    std::cout << "  memories over the own build: " << own["hero_memories"].dump() << "\n";
    SkillsEditor::applyTraitSupports(own, game.skills, game.traits);
    try {
        std::printf("  own build DPS %.4gT, with the log's skills, talents and traits %.4gT\n", ownBefore / 1e12,
                    tob::buildDps(game, own) / 1e12);
    } catch (const std::exception& e) {
        std::cout << "  imported DPS failed: " << e.what() << "\n";
    }
    {
        // The log's slates over the owner's build: placed, with their mods; the Slates tab fills in the copies.
        nlohmann::json slateOwn = readJson(dataDir / "builds" / "youga_ultimate_one.json");
        std::vector<std::string> slateNotes;
        slateOwn["slates"] = gamelog::importSlates(text, boards, ids, data.slates, slateOwn["slates"], slateNotes);
        for (const auto& n : slateNotes) std::cout << "  slate note: " << n << "\n";
        SlateEditor slateTab(data.slates);
        slateTab.setBuild(&slateOwn);
        for (const auto& s : slateOwn["slates"])
            std::cout << "  slate " << s.value("name", "") << " " << s.value("shape", "") << " rot " << s.value("rotation", 0)
                      << (s.value("flip", false) ? " flipped" : "") << " at " << s.value("cell", nlohmann::json()).dump() << ": "
                      << s.value("lines", nlohmann::json::array()).dump() << " cores "
                      << s.value("core_talents", nlohmann::json::array()).dump() << "\n";
        for (const QString& p : SlateEditor::problems(slateOwn)) std::cout << "  slate problem: " << p.toStdString() << "\n";
        std::printf("  only the log's slates: %.4gT\n", tob::buildDps(game, slateOwn) / 1e12);
    }
    {
        // The log's Pact page over the owner's build.
        nlohmann::json pactOwn = readJson(dataDir / "builds" / "youga_ultimate_one.json");
        std::vector<std::string> pactNotes;
        const nlohmann::json pacts = gamelog::importPacts(text, ids, data.fates, readJson(json / "pactspirit_ids_owner.json")["servants"],
                                                          pactNotes);
        for (const auto& n : gamelog::applyPacts(pactOwn, pacts)) pactNotes.push_back(n);
        for (const auto& n : pactNotes) std::cout << "  pact note: " << n << "\n";
        PactEditor::writeLines(pactOwn, data.pactspirits, data.fates);
        for (const auto& p : pactOwn["pactspirits"]) std::cout << "  pact " << p.value("name", "") << ": " << p["fates"].dump() << "\n";
        std::printf("  only the log's Pactspirits: %.4gT\n", tob::buildDps(game, pactOwn) / 1e12);
    }
    for (const char* part : {"skills", "talents", "traits", "memories"}) {
        nlohmann::json one = readJson(dataDir / "builds" / "youga_ultimate_one.json");
        gamelog::Character only;
        if (std::string(part) == "skills") only.skills = character.skills;
        if (std::string(part) == "talents") only.talents = character.talents;
        if (std::string(part) == "traits") {
            only.hero = character.hero;
            only.traits = character.traits;
            only.memoryLevels = character.memoryLevels;
        }
        if (std::string(part) == "memories") {
            only.memoryLevels = character.memoryLevels;
            only.memories = character.memories;
        }
        gamelog::applyCharacter(one, only);
        HeroEditor oneHero(game.traits, data.crafting);
        oneHero.setBuild(&one);
        oneHero.refreshMemoryLines();
        SkillsEditor::applyTraitSupports(one, game.skills, game.traits);
        std::printf("  only the log's %s: %.4gT\n", part, tob::buildDps(game, one) / 1e12);
    }
}

// The game folder's log, also where the folders' letters are in another case than the app writes them (Linux tells those apart).
void checkGameFolder() {
    const QTemporaryDir game;
    const QDir dir(game.path());
    check(gamefolder::logIn(game.path()).isEmpty() && gamefolder::logIn("").isEmpty(), "a folder without the game's log gives none");
    dir.mkpath("UE_Game/Torchlight/Saved/Logs");
    std::ofstream(std::filesystem::path(dir.filePath("UE_Game/Torchlight/Saved/Logs/UE_game.log").toStdWString())) << "log";
    check(QFile::exists(gamefolder::logIn(game.path())) && QFile::exists(gamefolder::logIn(dir.filePath("UE_Game/Torchlight/Saved/Logs"))),
          "the game's log is found from the install folder and from its Logs folder");
}

} // namespace

void selftestImport(const Selftest& self) {
    checkGameFolder();
    checkGameLogGear(self);
    checkGameLogCharacter(self);
    if (const char* logPath = env("TOB_GAMELOG")) printGameLog(self, logPath);
}
