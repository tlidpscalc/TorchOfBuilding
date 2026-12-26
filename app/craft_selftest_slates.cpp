// The Crafter self-check, area "slates" (craft_selftest.h).
// Divinity Slates: the board, the inventory, copying slates, Nether King slates and their DPS.
#include "craft_selftest.h"

#include "DpsAsk.h"
#include "GameImages.h"
#include "SlateEditor.h"
#include "Theme.h"

#include "tob/Build.h"
#include "tob/SkillDps.h"
#include "tob/Upgrades.h"

#include <QElapsedTimer>
#include <QHelpEvent>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPalette>
#include <QPushButton>
#include <QShortcut>
#include <QToolButton>

#include <cmath>
#include <cstdio>
#include <thread>

namespace {

// Judgment's boost skips Prairie, and scales Fallen Starlight's Mana consumed (not its interval) and restore (owner, 2026-12-05).
void checkJudgmentScaling(const nlohmann::json& js) {
    check(!js[3].contains("effective_lines"), "Judgment does not boost Prairie, which only copies (owner)");
    check(scaleLine("Consumes 4% of current Mana when casting a Main Skill. Interval: 0.03s", 1.4) ==
              "Consumes 5.6% of current Mana when casting a Main Skill. Interval: 0.03s",
          "Judgment boosts Fallen Starlight's Mana consumed, not its interval");
    check(scaleLine("Restores 1% Missing Life and Energy Shield when Blocking", 1.4) ==
              "Restores 1.4% Missing Life and Energy Shield when Blocking",
          "Judgment boosts Fallen Starlight's restore on Block");
    check(scaleLine("+1 Mana per 6 Intelligence(Max Active Divinity: 1)", 1.47) == "+1.47 Mana per 6 Intelligence(Max Active Divinity: 1)",
          "Judgment keeps a rate's fraction (GRosa2_Mana's sheet: 161 Mana from 1.47 per 6 Intelligence)");
    check(scaleLine("Regenerates 0.4% Mana per second while Focus Blessing is active(Max Active Divinity: 1)", 1.52) ==
                  "Regenerates 0.608% Mana per second while Focus Blessing is active(Max Active Divinity: 1)" &&
              scaleLine("Regenerates 0.4% Mana per second while Focus Blessing is active(Max Active Divinity: 1)", 1.59) ==
                  "Regenerates 0.636% Mana per second while Focus Blessing is active(Max Active Divinity: 1)",
          "Judgment boosts regeneration, to three decimals (owner's screenshots at +52% and +59%)");
    check(scaleLine("+1 Max Focus Blessing Stacks", 1.47) == "+1 Max Focus Blessing Stacks", "a count still rounds");
    check(scaleLine("0.3% Attack Speed for every 1% of Life lost(Max Active Divinity: 1)", 1.4) ==
              "0.42% Attack Speed for every 1% of Life lost(Max Active Divinity: 1)",
          "Judgment keeps a % rate's two decimals, not the \"every 1%\" (A Corner of Divinity, GRosa2_Mana's sheet)");
}

// Batch delete in the Slate Inventory: slates on the board are not in it, so never picked or deleted.
// Prairie copying a Nether King's per-slate Brand: the copy counts the slates touching the Nether King, not the
// Prairie's (owner, tested in game 2026-12-04, Banishment; reported by a player: +1% Max Elemental Resistance per
// adjacent Divinity Slate gave +6%, +3 its own and +3 the copy), and the card shows it as one red node, not two.
void checkSparksCopiesNetherKing(const CraftData& data) {
    const std::string perSlate = "When Banishment is active, for every 1 adjacent Divinity Slate, gains: | +1% Max Elemental Resistance";
    // Banishment's cells (3,5), (4,4), (5,3); Offspring 2 holds the Brand.
    const nlohmann::json king = {{"name", "Nether King"}, {"kind", "netherking"}, {"slate", "Nether King's Divinity"},
                                 {"shape", "Nether King"}, {"divinity", "Banishment"}, {"rotation", 0}, {"cell", {3, 5}},
                                 {"fixed", nlohmann::json::array()}, {"branded", {"+9% damage", "+9% damage", perSlate}}};
    auto one = [](int col, int row) {
        return nlohmann::json{{"name", "Neighbour"}, {"kind", "custom"}, {"shape", "1x1"}, {"rotation", 0},
                              {"cell", {col, row}}, {"lines", {"+1% damage"}}};
    };
    nlohmann::json build = {{"slates", {king, one(3, 4), one(2, 5)}}};
    build["slates"].push_back({{"name", "Prairie"}, {"kind", "sparks"}, {"slate", "When Sparks Set the Prairie Ablaze"},
                               {"side", "All"}, {"shape", "1x1"}, {"rotation", 0}, {"cell", {5, 2}}});   // above (5,3)
    SlateEditor editor(data.slates);
    editor.setBuild(&build);
    const auto& slates = build["slates"];
    const nlohmann::json expanded = {"When Banishment is active, for every 1 adjacent Divinity Slate, gains:",
                                     "+3% Max Elemental Resistance"};
    const auto own = slates[0].value("lines", nlohmann::json::array());
    check(std::find(own.begin(), own.end(), "+3% Max Elemental Resistance") != own.end(),
          "Banishment: +1% Max Elemental Resistance for each of its 3 touching slates");
    check(slates[3].value("lines", nlohmann::json()) == expanded,
          "Prairie's copy of a per-slate Brand counts the Nether King's touching slates (+3%, not +1%)");
    const ItemCard card = editor.slateCard(3);
    int rows = 0;
    bool red = false;
    for (const ItemCard::Row& r : card.rows)
        if (r.text.contains("Max Elemental Resistance")) {
            ++rows;
            red = r.marker == QColor("#e8443a") && r.text.contains("adjacent Divinity Slate, gains:");
        }
    check(rows == 1 && red, "Prairie's card shows the copied Nether King Brand as one red node");

    // A Brand for another Divinity is off on the Nether King, and so is its copy.
    build["slates"][0]["branded"][2] = "When Judgment is active, for every 1 Divinity Slate along the connecting line, gain: | +3% Aura Effect";
    editor.setBuild(&build);
    check(slates[3].value("lines", nlohmann::json::array()).empty() &&
              slates[3].value("inactive_lines", nlohmann::json::array()).size() == 2,
          "a copied \"When Judgment is active\" Brand is off on a Banishment board");
}

// A per-slate Nether King Brand on the cards: its own value with the count in brackets, "+1% Max Elemental
// Resistance (3)", never the total "+3%" (owner, 2026-12-05), on the Nether King's card, its Offspring's and the
// Prairie copying it; the lines the engine reads keep the total.
void checkPerSlateCount(const CraftData& data) {
    const nlohmann::json king = {{"name", "Nether King"}, {"kind", "netherking"}, {"slate", "Nether King's Divinity"},
                                 {"shape", "Nether King"}, {"divinity", "Banishment"}, {"rotation", 0}, {"cell", {3, 5}},
                                 {"fixed", nlohmann::json::array()},
                                 {"branded", {"+9% damage", "+9% damage",
                                              "When Banishment is active, for every 1 adjacent Divinity Slate, gains: | "
                                              "+1% Max Elemental Resistance"}}};
    auto one = [](int col, int row) {
        return nlohmann::json{{"name", "Neighbour"}, {"kind", "custom"}, {"shape", "1x1"}, {"rotation", 0},
                              {"cell", {col, row}}, {"lines", {"+1% damage"}}};
    };
    nlohmann::json build = {{"slates", {king, one(3, 4), one(2, 5)}}};
    build["slates"].push_back({{"name", "Prairie"}, {"kind", "sparks"}, {"slate", "When Sparks Set the Prairie Ablaze"},
                               {"side", "All"}, {"shape", "1x1"}, {"rotation", 0}, {"cell", {5, 2}}});
    SlateEditor editor(data.slates);
    editor.setBuild(&build);
    auto reads = [](const ItemCard& card) {
        bool counted = false, total = false;
        for (const ItemCard::Row& r : card.rows) {
            counted = counted || r.text.contains("gains:\n+1% Max Elemental Resistance (3)");
            total = total || r.text.contains("+3% Max Elemental Resistance");
        }
        return counted && !total;
    };
    const auto lines = build["slates"][3].value("lines", nlohmann::json::array());
    check(std::find(lines.begin(), lines.end(), "+3% Max Elemental Resistance") != lines.end(),
          "the engine still reads a per-slate Brand's total (+3%)");
    check(reads(editor.slateCard(3)), "Prairie's card: a copied per-slate Brand reads \"+1% ... (3)\", not +3%");
    check(reads(editor.slateCard(0)), "the Nether King's card: its per-slate Brand reads \"+1% ... (3)\"");
    check(reads(editor.slateCard(0, {5, 3})), "the Offspring's card: its per-slate Brand reads \"+1% ... (3)\"");

    // A gain marked "(multiplies)" multiplies once per slate (a player's clip, 2026-12-26): 1.03^3, not +9%. A line
    // saved by an older version is worked out again when the build is opened.
    build["slates"][0]["branded"][2] = "When Banishment is active, for every 1 adjacent Divinity Slate, gains: | "
                                       "+3% additional Max Energy Shield (multiplies)";
    build["slates"][0]["lines"] = {"+9% additional Max Energy Shield (multiplies)"};
    editor.setBuild(&build);
    for (std::size_t k : {0, 3}) {
        const auto now = build["slates"][k].value("lines", nlohmann::json::array());
        check(std::find(now.begin(), now.end(), "+9.2727% additional Max Energy Shield (multiplies)") != now.end() &&
                  std::find(now.begin(), now.end(), "+9% additional Max Energy Shield (multiplies)") == now.end(),
              "a per-slate \"(multiplies)\" Brand multiplies once per slate (1.03^3)");
    }
}

// Slate crafting's offered talents on a Nether King's Divinity, per Divinity: its Fixed nodes take the Nether King's
// Fixed Ultimates and its Micro, Medium and Legendary Medium nodes (the owner's price-checked slates; owner 2026-12-07:
// these are not Brands); its Brands the Nether King's Brand Ultimates and every god's and profession's Micro, Medium
// and Legendary Medium talents (tlidb's Divine Remnant pages; a player's report, 2026-12-07: only the Nether King's were
// offered). Divinity-only lines stay with their Divinity.
void checkNetherKingCraftCounts(const CraftData& data) {
    for (const char* divinity : {"Judgment", "Contamination", "Banishment"}) {
        nlohmann::json build = {{"slates", {{{"name", "Nether King"}, {"kind", "netherking"}, {"slate", "Nether King's Divinity"},
                                             {"shape", "Nether King"}, {"divinity", divinity}, {"rotation", 0},
                                             {"fixed", nlohmann::json::array()}, {"branded", nlohmann::json::array()}}}}};
        SlateEditor editor(data.slates);
        editor.setBuild(&build);
        editor.selectSlateForTest(0);
        editor.openCrafter();
        editor.craftSelectForTest(0);   // Fixed 1
        auto fixed = editor.craftOptionCountsForTest();
        editor.craftSelectForTest(2);   // the Brand's Source
        auto brand = editor.craftOptionCountsForTest();
        editor.craftSearchForTest("Fervor");
        const bool fervor = editor.craftOptionsForTest().contains("+8% additional Physical Damage while having Fervor");
        editor.craftSearchForTest("Ranger");
        const bool ranger = !editor.craftOptionsForTest().isEmpty();
        editor.craftSearchForTest("Fire Resistance");
        const bool nkMedium = editor.craftOptionsForTest().contains("+7% Fire Resistance");   // a Nether King Medium: Fixed only
        editor.craftSearchForTest("Contamination is active");
        const int contamination = static_cast<int>(editor.craftOptionsForTest().size());
        std::printf("    Nether King %s: Fixed %d (Ultimate %d); Brand %d (Micro %d, Medium %d, Legendary %d, Ultimate %d; "
                    "god and profession %d)\n",
                    divinity, fixed["all"], fixed["ultimate"], brand["all"], brand["other"], brand["medium"], brand["legendary"],
                    brand["ultimate"], brand["god"]);
        const bool isJudgment = std::string(divinity) == "Judgment", isContamination = std::string(divinity) == "Contamination";
        check(fixed["ultimate"] == (isJudgment ? 16 : 15) && fixed["all"] == fixed["ultimate"] + 61 && fixed["god"] == 0,
              std::string("Nether King ") + divinity + ": its Fixed nodes offer its Fixed Ultimates and its 61 Micro, Medium and Legendary Medium nodes");
        check(brand["god"] > 400 && fervor && ranger,
              std::string("Nether King ") + divinity + ": its Brands offer the gods' and professions' talents (God of War's Fervor, Ranger's)");
        check(brand["all"] == brand["god"] + brand["ultimate"] && !nkMedium,
              std::string("Nether King ") + divinity + ": its Brands offer none of its own Micro, Medium or Legendary Medium nodes");
        check(contamination == (isContamination ? 7 : 0),
              std::string("Nether King ") + divinity + ": Contamination's Brands only on a Contamination");
        editor.crafterForTest()->hide();
    }
}

void checkSlateBatchDelete(const CraftData& data) {
    nlohmann::json build = {{"slates", nlohmann::json::array()}};
    SlateEditor tab(data.slates);
    tab.setBuild(&build);
    for (const char* god : {"Goddess of Knowledge", "God of War", "God of Might", "Goddess of Hunting", "Goddess of Deception"})
        tab.addSlate(tab.newSlate("god", god, "L"));
    tab.placeSlate(0, {2, 2}, std::pair{0, 0});
    int changes = 0;
    QObject::connect(&tab, &SlateEditor::changed, [&changes] { ++changes; });
    InventoryPicker* picker = tab.pickerForTest();
    tab.clickTileForTest(1, Qt::NoModifier);
    tab.clickTileForTest(3, Qt::ShiftModifier);
    tab.clickTileForTest(0, Qt::ControlModifier);   // on the board: not in the inventory
    check(picker->picked() == std::vector<long long>{2, 3, 4}, "Shift-click picks a run of slates in the Slate Inventory");
    if (const char* shot = env("TOB_BATCH_SLATE_SHOT")) {
        tab.resize(1280, 820);
        tab.show();
        QApplication::processEvents();
        tab.grab().save(shot);
        tab.hide();
    }
    const std::string placed = build["slates"][0].value("name", ""), last = build["slates"][4].value("name", "");
    check(tab.deletePicked(false) == 3 && changes == 1 && build["slates"].size() == 2 &&
              build["slates"][0].value("name", "") == placed && build["slates"][0].contains("cell") &&
              build["slates"][1].value("name", "") == last && tab.inventoryForTest() == QStringList{QString::fromStdString(last)},
          "Delete takes the 3 picked slates out in one change; the slate on the board stays");
    picker->setSelectMode(true);
    picker->selectAll();
    check(picker->picked() == std::vector<long long>{2} && tab.deletePicked(false) == 1 && build["slates"].size() == 1 &&
              build["slates"][0].contains("cell"),
          "Select all in select mode picks the inventory's slates only");
}

// The Slate Inventory's hover DPS (owner, 2026-11-22): an inventory slate's own lines added to the build as it is,
// worked out off the window's thread and shown in its card; where it may go on the board is not counted, so a
// copying slate has none. Mia_Sage_2's last Fallen Starlight, alone in an otherwise empty board's inventory, must
// read as it does placed alone on the board (nothing there to copy or boost it).
void checkSlateInventoryDps(const tob::GameData& game, const CraftData& data, const nlohmann::json& mia) {
    nlohmann::json build = mia, starlight = mia["slates"][7];
    for (const char* key : {"cell", "unsettled", "effective_lines", "core_talent_effect", "status", "inactive_lines"})
        starlight.erase(key);
    build["slates"] = nlohmann::json::array({starlight});
    SlateEditor tab(data.slates);
    tab.setDpsFunction([&game](const nlohmann::json& b) {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        return tob::buildDps(game, b);
    });
    tab.setBuild(&build);
    tab.addSlate(tab.newSlate("Sparks of Moth Fire"));
    nlohmann::json placed = build;
    SlateEditor placer(data.slates);
    placer.setBuild(&placed);
    bool counts = false;
    for (int r = 0; r < 6 && !counts; ++r)
        for (int c = 0; c < 6 && !counts; ++c) counts = placer.placeSlate(0, {c, r});
    const double expected = tob::buildDps(game, placed) / tob::buildDps(game, build) - 1.0;

    QElapsedTimer clock;
    clock.start();
    const std::optional<QString> first = tab.inventoryDpsNote(0);
    const qint64 askMs = clock.elapsed();
    std::optional<QString> note = first;
    while (note && note->contains("Working out") && clock.elapsed() < 30000) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        note = tab.inventoryDpsNote(0);
    }
    std::printf("    Inventory slate hover: %s\n", note ? qPrintable(*note) : "(none)");
    check(first && first->contains("Working out") && askMs < 250, "an inventory slate's hover DPS is worked out in the background");
    check(counts && note && note->contains("Adding its lines to the build") && note->contains(dpsPercent(expected)) &&
              std::abs(expected) > 1e-6,
          "an inventory slate's hover shows what its own lines add, as placed alone on the board");
    const std::optional<QString> sparks = tab.inventoryDpsNote(1);
    check(sparks && sparks->contains("No lines of its own") && !sparks->contains("Adding"),
          "a copying slate in the inventory has no lines of its own to count");

    // The card: hovering the tile shows the line in it once worked out.
    tab.resize(1280, 820);
    tab.show();
    QApplication::processEvents();
    std::vector<ItemTile*> tiles;
    for (ItemTile* t : tab.findChildren<ItemTile*>())
        if (t->isVisible()) tiles.push_back(t);
    if (!tiles.empty()) emit tiles.front()->hovered();
    auto cardText = [&tab] {
        QString text;
        if (auto* popup = tab.findChild<ItemCardPopup*>(); popup && popup->isVisible())
            for (QLabel* l : popup->findChildren<QLabel*>()) text += l->text() + QChar(0x0a);
        return text;
    };
    check(cardText().contains("Adding its lines to the build"), "the inventory slate's card shows its hover DPS");
    // Batch delete still picks after a hover.
    tab.clickTileForTest(0, Qt::NoModifier);
    tab.clickTileForTest(1, Qt::ShiftModifier);
    check(tab.pickerForTest()->picked() == std::vector<long long>{1, 2}, "Shift-click still picks slates after a hover");
    tab.hide();
    tab.waitForDps();
}

// Slates: each slate's search includes where it is now, at exactly the build's DPS (the copies and Nether
// King worked out on a copy agree with the board), and the tooltip has its worth and best spot.
void checkSlateDpsSearch(const Selftest& self) {
    const CraftData& data = self.data;
    const tob::GameData& game = self.game;
    const nlohmann::json myth = readJson(self.dataDir / "builds" / "youga_myth_test.json");
    nlohmann::json slateBuild = myth;
    SlateEditor slateDps(data.slates);
    slateDps.setDpsFunction([&game](const nlohmann::json& b) { return tob::buildDps(game, b); });
    slateDps.setBuild(&slateBuild);
    const double slateBase = tob::buildDps(game, slateBuild);
    bool nowMatches = true;
    int total = 0;
    QElapsedTimer slateClock;
    slateClock.start();
    for (int i = 0; i < static_cast<int>(slateBuild["slates"].size()); ++i) {
        int checked = 0;
        const auto spots = slateDps.placements(i, &checked);
        total += checked;
        const auto here = std::find_if(spots.begin(), spots.end(), [](const auto& p) { return p.text == "Where it is now"; });
        nowMatches = nowMatches && here != spots.end() && std::abs(here->dps / slateBase - 1.0) < 1e-9;
        std::printf("    slate %d: %d placements, best \"%s\" %.4gT (now %.4gT)\n", i + 1, checked,
                    qPrintable(spots.empty() ? QString() : spots.front().text), spots.empty() ? 0.0 : spots.front().dps / 1e12,
                    here != spots.end() ? here->dps / 1e12 : 0.0);
    }
    const QString slateTip = slateDps.slateTooltip(0);
    std::printf("    %d placements in %lld ms\n    slate 1 tooltip: %s\n", total, static_cast<long long>(slateClock.elapsed()),
                qPrintable(slateTip));
    check(nowMatches && total > static_cast<int>(slateBuild["slates"].size()) && slateTip.contains("Without it:") &&
              !slateTip.contains("Best spot:"),
          "slate tooltips: DPS without it; the placement search agrees with the board where it is now");
    // Optimize board (owner, 2026-11-02): moves only while they raise the DPS, and the board it leaves reads that DPS.
    {
        nlohmann::json optimized = slateBuild;
        SlateEditor optimizer(data.slates);
        optimizer.setDpsFunction([&game](const nlohmann::json& b) { return tob::buildDps(game, b); });
        optimizer.setBuild(&optimized);
        QElapsedTimer clock;
        clock.start();
        const auto r = optimizer.optimizeBoard(false);
        std::printf("    optimize board: %d moves, %d tried, %.4gT -> %.4gT in %lld ms\n", r.moves, r.tried, r.from / 1e12, r.to / 1e12,
                    static_cast<long long>(clock.elapsed()));
        for (const QString& step : r.steps) std::printf("      %s\n", qPrintable(step));
        check(r.tried > 0 && r.to >= r.from && std::abs(tob::buildDps(game, optimized) / r.to - 1.0) < 1e-9 &&
                  SlateEditor::problems(optimized).isEmpty() && (r.moves > 0 || optimized["slates"] == slateBuild["slates"]),
              "Optimize board only makes moves that raise the DPS, and leaves a legal board at that DPS");
    }
}

// Slate hover cards as the game's (owner, 2026-11-02), on Girth's board (a god slate on Judgment's line, Fallen
// Starlight, Pedigree of Gods, Judgment) and Mia's (Prairie).
void checkSlateHoverCards(const Selftest& self) {
    const CraftData& data = self.data;
    const std::filesystem::path& dataDir = self.dataDir;
    nlohmann::json rosa = readJson(dataDir / "builds" / "Girth_Rosa.json");
    SlateEditor cards(data.slates);
    cards.setBuild(&rosa);
    auto find = [&](const nlohmann::json& b, const std::string& kind, const std::string& slate) {
        for (int i = 0; i < static_cast<int>(b["slates"].size()); ++i)
            if (b["slates"][i].value("kind", "") == kind && (slate.empty() || b["slates"][i].value("slate", "") == slate)) return i;
        return -1;
    };
    auto texts = [](const ItemCard& c) {
        QStringList out;
        for (const auto& r : c.rows) out << r.text;
        return out.join(" / ");
    };
    auto heads = [](const ItemCard& c) {
        QStringList out;
        for (const auto& [k, h] : c.headings) out << h;
        return out;
    };
    const int god = find(rosa, "god", ""), nk = find(rosa, "netherking", ""), pedigree = find(rosa, "legendary", "Pedigree of Gods");
    const ItemCard godCard = cards.slateCard(god);
    const ItemCard nkCard = cards.slateCard(nk);
    const auto nkCells = rosa["slates"][nk];
    const std::vector<int> anchor = nkCells.value("cell", std::vector<int>{});
    // An Offspring: any of its cells other than the Source.
    ItemCard offCard;
    for (int c = 0; c < 6 && offCard.name.isEmpty(); ++c)
        for (int r = 0; r < 6 && offCard.name.isEmpty(); ++r)
            if (std::vector<int>{c, r} != anchor) {
                ItemCard probe = cards.slateCard(nk, {c, r});
                if (probe.name.endsWith("Offspring")) offCard = probe;
            }
    const ItemCard sourceCard = cards.slateCard(nk, {anchor[0], anchor[1]}, false, true);
    check(sourceCard.name.endsWith("'s Source") &&
              std::count_if(sourceCard.rows.begin(), sourceCard.rows.end(), [](const auto& r) { return r.brand; }) == 1 &&
              std::count_if(nkCard.rows.begin(), nkCard.rows.end(), [](const auto& r) { return r.brand; }) == 3,
          "with Alt, a Nether King's Source cell shows its Brand only");
    const ItemCard pedigreeCard = cards.slateCard(pedigree);
    std::printf("    god card: %s | %s\n    judgment card: %s | %s\n    offspring card: %s\n    pedigree card: %s\n",
                qPrintable(godCard.name), qPrintable(texts(godCard)), qPrintable(nkCard.name), qPrintable(texts(nkCard)),
                qPrintable(texts(offCard)), qPrintable(texts(pedigreeCard)));
    check(godCard.bands && heads(godCard).contains("Fixed Talent Nodes") && heads(godCard).contains("Brand Talent Nodes (3/3)") &&
              texts(godCard).contains("+21% Critical Strike Damage") && texts(godCard).contains("On Judgment's line"),
          "a god slate's card: Fixed and Brand Talent Nodes with the board's values and what it does to it");
    check(nkCard.rarity == "netherking" && nkCard.name == "Nether King's Divinity: Judgment" &&
              texts(nkCard).contains("Proliferation Direction: Clockwise") && texts(nkCard).contains("Judgment  Activated") &&
              texts(nkCard).contains("+5.6% additional Physical Damage while having Fervor") &&
              std::count_if(nkCard.rows.begin(), nkCard.rows.end(), [](const auto& r) { return r.brand; }) == 3,
          "a Nether King card: direction, Authority activated, Fixed and three Brand nodes");
    check(offCard.name == "Nether King's Divinity: Judgment's Offspring" && offCard.rows.size() == 2 &&
              offCard.rows.back().text == "Effect: (-30%)",
          "an Offspring cell's card shows its own Brand with Judgment's -30%");
    check(texts(pedigreeCard).contains("Last Stand") && texts(pedigreeCard).contains("(Max Active Divinity Slate: 1)"),
          "Pedigree of Gods' card lists its core talent and its cap");
    cards.selectSlateForTest(pedigree);
    cards.openCrafter();
    cards.craftSelectForTest(0);
    const QStringList coreOptions = cards.craftOptionsForTest();
    check(coreOptions.contains("Dying Dragon") && coreOptions.contains("Last Stand") && !coreOptions.contains("Peaceful Realm"),
          "Pedigree of Gods offers the New God's core talents, without its Realms");
    nlohmann::json mia = readJson(dataDir / "builds" / "Mia_Sage_2.json");
    SlateEditor miaCards(data.slates);
    miaCards.setBuild(&mia);
    const ItemCard prairie = miaCards.slateCard(find(mia, "sparks", "When Sparks Set the Prairie Ablaze"));
    check(heads(prairie).contains("Talents Affected") && texts(prairie).contains("Copies the last Talent on all adjacent slates") &&
              texts(prairie).contains("+1 Spell Skill Level"),
          "a copying slate's card says what it copies and lists the talents it took");
    // The slate crafting window (owner, 2026-11-02): slots on the left, what the selected one can hold on the
    // right, searchable and filtered by talent class; a pick goes through the panel's checks.
    cards.selectSlateForTest(god);
    cards.openCrafter();
    const QStringList godSlots = cards.craftSlotsForTest();
    cards.craftSelectForTest(4);   // Brand 3
    const QStringList allOptions = cards.craftOptionsForTest();
    cards.craftFilterForTest("Legendary", true);
    const QStringList legendary = cards.craftOptionsForTest();
    cards.craftFilterForTest("Legendary", false);
    cards.craftSearchForTest("Critical Strike");
    const QStringList searched = cards.craftOptionsForTest();
    cards.craftSearchForTest("");
    std::printf("    crafting a god slate: %d slots, %d options, %d legendary, %d for \"Critical Strike\"\n",
                int(godSlots.size()), int(allOptions.size()), int(legendary.size()), int(searched.size()));
    QString other;
    for (const QString& o : allOptions)
        if (o != QString::fromStdString(rosa["slates"][god]["branded"][2].get<std::string>()) && other.isEmpty()) other = o;
    cards.craftPickForTest(other);
    const bool picked = rosa["slates"][god]["branded"][2].get<std::string>() == other.toStdString();
    check(godSlots.size() == 5 && godSlots[0].startsWith("Fixed Talent Nodes|0.5% Critical Strike Damage") &&
              godSlots[2].startsWith("Brand Talent Nodes (3/3)|") && !allOptions.isEmpty() &&
              !legendary.isEmpty() && legendary.size() < allOptions.size() && !searched.isEmpty() &&
              searched.size() < allOptions.size() && picked,
          "the slate crafting window: a god slate's Fixed and Brand slots, its pool searchable and filtered, a pick inscribed");
    cards.selectSlateForTest(nk);
    cards.openCrafter();
    const QStringList nkSlots = cards.craftSlotsForTest();
    cards.craftSelectForTest(2);   // Brand 1
    const QStringList nkOptions = cards.craftOptionsForTest();
    cards.craftFilterForTest("Ultimate", true);
    const QStringList ultimate = cards.craftOptionsForTest();
    cards.craftFilterForTest("Ultimate", false);
    check(nkSlots.size() == 5 && nkSlots[0] == "Fixed Talent Nodes|+30% chance to inflict Damaging Ailments" && !nkOptions.isEmpty() &&
              !ultimate.isEmpty() && ultimate.size() < nkOptions.size() &&
              std::none_of(nkOptions.begin(), nkOptions.end(), [](const QString& o) { return o.startsWith("When Contamination is active"); }),
          "a Nether King slate's crafting lists the Nether King pool for its Brands, its Divinity's lines only");
    if (const char* shot = env("TOB_SLATECARD_SHOT")) {
        const QString base = QString(shot).chopped(4);
        cards.crafterForTest()->resize(1180, 760);
        QApplication::processEvents();
        cards.crafterForTest()->grab().save(base + "_crafter_nk.png");
        cards.selectSlateForTest(god);
        cards.openCrafter();
        cards.craftSelectForTest(4);
        QApplication::processEvents();
        cards.crafterForTest()->grab().save(base + "_crafter_god.png");
    }
    cards.crafterForTest()->hide();
    {
        // Hover cards have rounded corners and still paint their own background (owner, 2026-11-08).
        ItemCardPopup popup;
        popup.showCard(godCard, QRect(100, 100, 10, 10));
        QApplication::processEvents();
        const QImage img = popup.grab().toImage();
        check(qAlpha(img.pixel(img.width() / 2, img.height() / 2)) == 255, "a hover card paints its background");
        check(qAlpha(img.pixel(0, 0)) < 255, "a hover card has rounded corners");
        popup.hide();
    }
    if (const char* shot = env("TOB_SLATECARD_SHOT")) {
        const QString base = QString(shot).chopped(4);
        ItemCardPopup popup;
        int n = 0;
        for (const ItemCard* c : std::vector<const ItemCard*>{&godCard, &nkCard, &offCard, &pedigreeCard, &prairie}) {
            popup.showCard(*c, QRect(100, 100, 10, 10));
            QApplication::processEvents();
            popup.grab().save(base + QString("_%1.png").arg(++n));
        }
        popup.hide();
        cards.resize(1400, 900);
        cards.show();
        for (int k = 0; k < 3; ++k) QApplication::processEvents();
        cards.grab().save(base + "_board.png");
        cards.hide();
        miaCards.resize(1400, 900);
        miaCards.show();
        for (int k = 0; k < 3; ++k) QApplication::processEvents();
        miaCards.grab().save(base + "_board2.png");
        miaCards.hide();
    }
}

// The owner's Youga board has copying slates: where it is now still matches, and the spots differ.
void checkOwnSlates(const Selftest& self) {
    const CraftData& data = self.data;
    const tob::GameData& game = self.game;
    const std::filesystem::path& dataDir = self.dataDir;
    nlohmann::json ownBuild = readJson(dataDir / "builds" / "youga_ultimate_one.json");
    SlateEditor ownSlates(data.slates);
    ownSlates.setDpsFunction([&game](const nlohmann::json& b) { return tob::buildDps(game, b); });
    ownSlates.setBuild(&ownBuild);
    const double ownBase = tob::buildDps(game, ownBuild);
    bool ownMatches = true;
    for (int i = 0; i < static_cast<int>(ownBuild["slates"].size()); ++i) {
        int checked = 0;
        const auto spots = ownSlates.placements(i, &checked);
        const auto here = std::find_if(spots.begin(), spots.end(), [](const auto& p) { return p.text == "Where it is now"; });
        ownMatches = ownMatches && (here == spots.end() || std::abs(here->dps / ownBase - 1.0) < 1e-9);
        std::printf("    own slate %d (%s): %d placements, best \"%s\" %.4gT, worst %.4gT, now %.4gT\n", i + 1,
                    ownBuild["slates"][i].value("name", "").c_str(), checked,
                    qPrintable(spots.empty() ? QString() : spots.front().text), spots.empty() ? 0.0 : spots.front().dps / 1e12,
                    spots.empty() ? 0.0 : spots.back().dps / 1e12, here != spots.end() ? here->dps / 1e12 : 0.0);
    }
    check(ownMatches, "the owner's slate board: where each slate is now matches the build's DPS");
    {
        // The Slate Inventory search reads names and talents, not the file's field names (bug review, 2026-11-03).
        nlohmann::json bagBuild = ownBuild;
        for (auto& s : bagBuild["slates"]) s.erase("cell");
        SlateEditor bagTab(data.slates);
        bagTab.setBuild(&bagBuild);
        QLineEdit* search = nullptr;
        for (QLineEdit* e : bagTab.findChildren<QLineEdit*>())
            if (e->placeholderText() == "Search the inventory by name or talent") search = e;
        auto shown = [&bagTab] {
            int n = 0;
            for (ItemTile* t : bagTab.findChildren<ItemTile*>()) n += t->isHidden() ? 0 : 1;
            return n;
        };
        const int all = shown();
        int byField = -1, byName = -1;
        const QString name = QString::fromStdString(bagBuild["slates"][0].value("name", ""));
        if (search) {
            search->setText("rotation");
            byField = shown();
            search->setText(name);
            byName = shown();
        }
        std::printf("    slate inventory: %d shown, \"rotation\" %d, \"%s\" %d\n", all, byField, qPrintable(name), byName);
        check(search && all == static_cast<int>(bagBuild["slates"].size()) && byField == 0 && byName >= 1,
              "the Slate Inventory search finds a slate by its name, not by the file's field names");
    }
    // A real hover: entering a board cell under a slate shows its card, and resting there (the tooltip event) adds
    // the DPS part.
    {
        ownSlates.resize(1200, 800);
        ownSlates.show();
        for (int k = 0; k < 3; ++k) QApplication::processEvents();
        QString entered, shown;
        for (QToolButton* cell : ownSlates.findChildren<QToolButton*>()) {
            if (!cell->property("col").isValid() || !cell->isVisible()) continue;
            QEvent enter(QEvent::Enter);
            QApplication::sendEvent(cell, &enter);
            auto* card = ownSlates.findChild<ItemCardPopup*>();
            if (!card || !card->isVisible()) continue;
            auto cardText = [card] {
                QStringList t;
                for (QLabel* l : card->findChildren<QLabel*>()) t << l->text();
                return t.join(" / ");
            };
            entered = cardText();
            QHelpEvent hover(QEvent::ToolTip, cell->rect().center(), cell->mapToGlobal(cell->rect().center()));
            QApplication::sendEvent(cell, &hover);
            const QString waiting = cardText();
            QElapsedTimer wait;   // the DPS is worked out on other threads, and the card filled in when it comes
            wait.start();
            while (!cardText().contains("Without it:") && wait.elapsed() < 60000) QApplication::processEvents(QEventLoop::AllEvents, 50);
            std::printf("    while working: %s (%lld ms)\n", qPrintable(waiting.right(80)), static_cast<long long>(wait.elapsed()));
            shown = cardText();
            QEvent leave(QEvent::Leave);
            QApplication::sendEvent(cell, &leave);
            break;
        }
        std::printf("    hovered cell card: %s\n", qPrintable(shown.left(400)));
        check(entered.contains("Talent Nodes") && !entered.contains("Without it:") && shown.contains("Without it:"),
              "hovering a slate on the board shows its card, with the DPS worked out in the background once the pointer rests");
    }
}

// Divinity Slates: geometry, warnings, Sparks of Moth Fire, and the Youga slates unchanged.
void checkSlateBoard(const Selftest& self) {
    const CraftData& data = self.data;
    const tob::GameData& game = self.game;
    const std::filesystem::path& dataDir = self.dataDir;
    const double before = self.yougaDps;
    const auto t = SlateEditor::shapeCells("T", 1, {2, 1});   // a T turned a quarter, top-left at (2, 1)
    check(t.size() == 4 && std::all_of(t.begin(), t.end(), [](auto c) { return c.first >= 2 && c.second >= 1; }),
          "rotated T stays anchored at its top-left");
    check(!SlateEditor::onBoard({0, 0}) && SlateEditor::onBoard({2, 0}) && SlateEditor::onBoard({0, 2}),
          "board corners are cut off");
    auto sorted = [](std::vector<std::pair<int, int>> v) {
        std::sort(v.begin(), v.end());
        return v;
    };
    check(sorted(SlateEditor::shapeCells("S", 0, {0, 0}, true)) ==
              sorted({{0, 0}, {1, 0}, {1, 1}, {2, 1}}),
          "a flipped S is a Z");
    check(sorted(SlateEditor::shapeCells("L", 0, {0, 0}, true)) == sorted({{1, 0}, {1, 1}, {1, 2}, {0, 2}}),
          "an L can be flipped");
    check(SlateEditor::shapeCells("Pedigree of Gods", 2, {0, 0}).size() == 7 &&
              SlateEditor::shapeCells("Residence of Stars", 1, {0, 0}).size() == 8,
          "named legendary slates keep their fixed shapes");
    nlohmann::json slateBuild = readJson(dataDir / "builds" / "youga_ultimate_one.json");
    SlateEditor slates(data.slates);
    slates.setBuild(&slateBuild);
    check(std::abs(tob::calculateMainSkillDps(tob::loadBuild(game, slateBuild)).dps - before) <= before * 1e-9,
          "same DPS after the Slates tab loads the build");
    check(slateBuild["slates"][2].value("shape", "") == "Fallen Starlight" && slateBuild["slates"][4].value("shape", "") == "S" &&
              slateBuild["slates"][4].value("flip", false),
          "older slates get their shape from the title");
    nlohmann::json profession = {{"slates", {{{"name", "Old"}, {"kind", "god"}, {"god", "Artisan"}}}}};
    SlateEditor professionEditor(data.slates);
    professionEditor.setBuild(&profession);
    check(profession["slates"][0]["god"] == "God of Machines", "a profession slate becomes its god's slate");
    nlohmann::json board = {{"slates", nlohmann::json::array()}};
    board["slates"].push_back({{"name", "A"}, {"kind", "custom"}, {"shape", "Box"}, {"rotation", 0}, {"cell", {2, 2}},
                               {"lines", {"+9% damage", "+1 Spell Skill Level(Max Active Divinity: 1)"}}});
    board["slates"].push_back({{"name", "B"}, {"kind", "custom"}, {"shape", "Box"}, {"rotation", 0}, {"cell", {3, 3}},
                               {"lines", {"+1 Spell Skill Level(Max Active Divinity: 1)"}}});
    const QStringList issues = SlateEditor::problems(board);
    check(std::any_of(issues.begin(), issues.end(), [](const QString& s) { return s.contains("overlaps"); }),
          "overlapping slates are reported");
    check(std::any_of(issues.begin(), issues.end(), [](const QString& s) { return s.contains("applies once"); }),
          "a duplicate Max Active Divinity talent is reported");

    // The slate drag (owner, 2026-11-09): the slate's own shape follows the pointer, R turns it and F flips it on the
    // way, it lands turned so with the held cell under the pointer; dragged onto the inventory it is taken off; Esc
    // cancels.
    {
        nlohmann::json dragBuild = {{"slates", nlohmann::json::array()}};
        SlateEditor dragger(data.slates);
        dragger.setBuild(&dragBuild);
        dragger.addSlate(dragger.newSlate("god", "Goddess of Knowledge", "L"));
        dragger.resize(1300, 820);
        dragger.show();
        QApplication::processEvents();
        const nlohmann::json& slate = dragBuild["slates"][0];
        const int turn0 = slate.value("rotation", 0);
        const bool flip0 = slate.value("flip", false);
        const QPoint target = dragger.boardCellCentreForTest({2, 2});
        dragger.dragStartForTest(0, target + QPoint(0, 400));   // from the inventory, off the board first
        QWidget* ghost = dragger.dragGhostForTest();
        const QSize upright = ghost ? ghost->size() : QSize();
        auto press = [&](Qt::Key key) {
            QKeyEvent down(QEvent::KeyPress, key, Qt::NoModifier);
            QApplication::sendEvent(&dragger, &down);
        };
        press(Qt::Key_R);
        const QSize turned = ghost ? ghost->size() : QSize();
        press(Qt::Key_F);
        dragger.dragMoveForTest(target);
        if (const char* shot = env("TOB_TALENT_SHOT"); shot && ghost) ghost->grab().save(QString(shot).replace(".png", "_slate_drag.png"));
        const bool shown = ghost && ghost->isVisible() && upright.width() != upright.height() && turned == upright.transposed();
        dragger.dragEndForTest(true);
        QApplication::processEvents();
        const auto cells = SlateEditor::shapeCells("L", slate.value("rotation", 0),
                                                   {slate.value("cell", std::vector<int>{-9, -9})[0], slate.value("cell", std::vector<int>{-9, -9})[1]},
                                                   slate.value("flip", false));
        check(shown && !ghost->isVisible() && slate.value("rotation", 0) == (turn0 + 1) % 4 && slate.value("flip", false) != flip0 &&
                  std::find(cells.begin(), cells.end(), std::pair{2, 2}) != cells.end() && !slate.contains("unsettled"),
              "a slate dragged from the inventory shows its shape, turns and flips on the way and lands so under the pointer");
        // Esc: nothing changes.
        const nlohmann::json before = slate;
        dragger.dragStartForTest(0, target, std::pair{2 - slate["cell"][0].get<int>(), 2 - slate["cell"][1].get<int>()});
        press(Qt::Key_R);
        press(Qt::Key_Escape);
        QApplication::processEvents();
        check(slate == before && !ghost->isVisible(), "Esc cancels a slate drag");
        // Onto the inventory: taken off.
        TileGrid* tiles = nullptr;
        for (QWidget* w : dragger.findChildren<QWidget*>())
            if (auto* g = dynamic_cast<TileGrid*>(w)) tiles = g;
        dragger.dragStartForTest(0, target, std::pair{2 - slate["cell"][0].get<int>(), 2 - slate["cell"][1].get<int>()});
        if (tiles) dragger.dragMoveForTest(tiles->parentWidget()->mapToGlobal(tiles->parentWidget()->rect().center()));
        dragger.dragEndForTest(true);
        QApplication::processEvents();
        check(tiles && !slate.contains("cell") && dragger.inventoryForTest().size() == 1, "a slate dragged onto the inventory is taken off");
    }
}

// Pedigree of Gods' portrait has art for the cells the slate covers, however it is turned and flipped (owner, 2026-12-26: a
// quarter turn showed the picture's two empty corners): turns and flips that cover the same cells look the same.
void checkPedigreeTurns(const CraftData& data) {
    nlohmann::json build = {{"slates", nlohmann::json::array()}};
    SlateEditor board(data.slates);
    board.setBuild(&build);
    board.addSlate(board.newSlate("Pedigree of Gods"));
    board.resize(1300, 820);
    board.show();
    QApplication::processEvents();
    const QPoint away = board.boardCellCentreForTest({2, 2}) + QPoint(0, 400);
    std::map<std::vector<std::pair<int, int>>, std::vector<QImage>> looks;   // by the cells covered
    for (const bool flip : {false, true})
        for (int turn = 0; turn < 4; ++turn) {
            build["slates"][0]["rotation"] = turn;
            build["slates"][0]["flip"] = flip;
            board.dragStartForTest(0, away);
            auto cells = SlateEditor::shapeCells("Pedigree of Gods", turn, {0, 0}, flip);
            std::sort(cells.begin(), cells.end());
            if (QWidget* ghost = board.dragGhostForTest()) looks[cells].push_back(ghost->grab().toImage());
            if (const char* shot = env("TOB_TALENT_SHOT"); shot && !looks[cells].empty())
                looks[cells].back().save(QString(shot).replace(".png", QString("_pedigree_%1%2.png").arg(turn).arg(flip ? "f" : "")));
            board.dragEndForTest(false);
        }
    // The cells' order moves the faint lines between them by a shade: only a clear difference counts, on under 1% of it.
    auto alike = [](const QImage& a, const QImage& b) {
        if (a.isNull() || a.size() != b.size()) return false;
        int off = 0;
        for (int y = 0; y < a.height(); ++y)
            for (int x = 0; x < a.width(); ++x) {
                const QColor p = a.pixelColor(x, y), q = b.pixelColor(x, y);
                off += std::abs(p.red() - q.red()) + std::abs(p.green() - q.green()) + std::abs(p.blue() - q.blue()) > 60;
            }
        return off * 100 < a.width() * a.height();
    };
    bool same = looks.size() == 2;
    for (const auto& [cells, images] : looks)
        same = same && images.size() == 4 && std::all_of(images.begin(), images.end(), [&](const QImage& i) { return alike(i, images[0]); });
    checkPicture(same, "Pedigree of Gods' portrait fills its cells however it is turned and flipped");
}

// A slate's picture in the inventory, its card and Add Slate is drawn as the board draws it, in its own shape
// (owner, 2026-11-09); Pedigree of Gods keeps its portrait.
void checkSlateIcons(const Selftest& self) {
    const CraftData& data = self.data;
    nlohmann::json shelf = {{"slates", nlohmann::json::array()}};
    SlateEditor icons(data.slates);
    icons.setBuild(&shelf);
    const char* godShapes[] = {"L", "T", "Box", "S", "Z", "L"};
    int k = 0;
    for (const char* g : {"Goddess of Knowledge", "Goddess of Deception", "God of War", "God of Machines", "Goddess of Hunting", "God of Might"})
        icons.addSlate(icons.newSlate("god", g, godShapes[k++]));
    for (const char* n : {"When Sparks Set the Prairie Ablaze", "Sparks of Moth Fire", "Fallen Starlight", "A Corner of Divinity",
                          "Residence of Stars", "Space Rift", "Pedigree of Gods", "Nether King's Divinity"})
        icons.addSlate(icons.newSlate(n));
    const ItemCard godCard = icons.slateCard(0), pedigreeCard = icons.slateCard(12), kingCard = icons.slateCard(13);
    checkPicture(!godCard.picture.isNull() && godCard.picture.devicePixelRatio() == 2.0 && !pedigreeCard.picture.isNull() &&
                     pedigreeCard.picture.devicePixelRatio() == 1.0 && !kingCard.picture.isNull() && kingCard.picture.devicePixelRatio() == 1.0,
                 "a slate's card shows it as the board draws it; Pedigree of Gods its portrait, a Nether King its skulls");
    if (const char* shot = env("TOB_TALENT_SHOT")) {
        icons.resize(1300, 820);
        icons.show();
        QApplication::processEvents();
        icons.grab().save(QString(shot).replace(".png", "_slate_icons.png"));
        if (QDialog* add = icons.addSlateDialog()) {
            add->show();
            QApplication::processEvents();
            add->grab().save(QString(shot).replace(".png", "_slate_add.png"));
            add->close();
        }
        icons.hide();
    }
}

// Duplicate (a tester's request, 2026-12-23): the same slate in the inventory, off the board, with no loadout id yet.
void checkSlateDuplicate(const CraftData& data) {
    nlohmann::json bag = {{"slates", nlohmann::json::array()}};
    SlateEditor editor(data.slates);
    editor.setBuild(&bag);
    editor.addSlate(editor.newSlate("god", "Goddess of Knowledge", "Z"));
    editor.placeSlate(0, {2, 2}, std::pair{0, 0});
    bag["slates"][0]["uid"] = 7;
    const nlohmann::json before = bag["slates"][0];
    const bool done = editor.slateAction(0, "Duplicate") && bag["slates"].size() == 2;
    nlohmann::json bare = before;
    bare.erase("cell");
    bare.erase("uid");
    check(done && before.contains("cell") && bag["slates"][0] == before && bag["slates"][1] == bare,
          "Duplicate puts a copy of a slate on the board into the inventory and leaves the slate as it is");
    check(done && editor.slateAction(1, "Shape: L") && bag["slates"][0] == before, "editing the copy leaves the first slate alone");
}

// The Slate Inventory (owner, 2026-11-02): Add Slate crafts into it, a drop places a slate, one that does not
// fit (or is over its kind's cap) lands but is not counted until moved to a free spot; right-click actions.
void checkSlateInventory(const Selftest& self) {
    const CraftData& data = self.data;
    nlohmann::json bag = {{"slates", nlohmann::json::array()}};
    SlateEditor inventory(data.slates);
    inventory.setBuild(&bag);
    inventory.addSlate(inventory.newSlate("god", "Goddess of Knowledge", "Z"));
    const nlohmann::json& first = bag["slates"][0];
    check(first.value("name", "") == "Goddess of Knowledge's Divinity (Z)" && first.value("shape", "") == "S" &&
              first.value("flip", false) && !first.contains("cell") && inventory.inventoryForTest() == QStringList{QString::fromStdString(first.value("name", ""))},
          "Add Slate puts a god slate in the shape chosen into the inventory");
    check(inventory.placeSlate(0, {2, 2}, std::pair{0, 0}) && bag["slates"][0].contains("cell") && inventory.inventoryForTest().isEmpty(),
          "a slate dropped on a free spot is placed and leaves the inventory");
    inventory.addSlate(inventory.newSlate("god", "God of War", "T"));
    check(!inventory.placeSlate(1, {2, 2}, std::pair{0, 0}) && bag["slates"][1].contains("cell") &&
              bag["slates"][1].value("unsettled", "") == "it overlaps another slate",
          "a slate dropped on another lands there but is not counted");
    const QStringList notCounted = SlateEditor::problems(bag);
    check(std::any_of(notCounted.begin(), notCounted.end(), [](const QString& w) { return w.contains("not counted"); }),
          "a slate not counted is reported");
    check(inventory.placeSlate(1, {1, 4}, std::pair{0, 0}) && !bag["slates"][1].contains("unsettled"),
          "moved to a free spot it counts again");
    inventory.addSlate(inventory.newSlate("When Sparks Set the Prairie Ablaze"));
    inventory.addSlate(inventory.newSlate("When Sparks Set the Prairie Ablaze"));
    check(inventory.placeSlate(2, {2, 0}) && !inventory.placeSlate(3, {3, 0}) &&
              bag["slates"][3].value("unsettled", "").find("at most 1") != std::string::npos,
          "a second Prairie on the board is over the cap and not counted");
    inventory.takeOffBoard(2);
    check(!bag["slates"][2].contains("cell") && !bag["slates"][3].contains("unsettled"),
          "taking the first Prairie off lets the second count");
    check(inventory.slateAction(0, "Shape: Box") && bag["slates"][0].value("name", "") == "Goddess of Knowledge's Divinity (2x2)",
          "a god slate reshaped from the right-click menu is renamed with its shape");
    {   // A Legendary talent rolls once on a god slate (owner, 2026-11-02).
        std::string legendary;
        for (const auto& e : data.slates["pools"]["Goddess of Knowledge"])
            if (e.value("kind", "") == "legendary") {
                legendary = e.value("text", "");
                break;
            }
        inventory.selectSlateForTest(0);
        inventory.openCrafter();
        inventory.craftSelectForTest(0);   // Fixed 1
        inventory.craftPickForTest(QString::fromStdString(legendary));
        inventory.craftSelectForTest(2);   // Brand 1
        inventory.craftPickForTest(QString::fromStdString(legendary));
        inventory.crafterForTest()->hide();
        const nlohmann::json& god = bag["slates"][0];
        check(!legendary.empty() && god.value("fixed", nlohmann::json::array()) == nlohmann::json{legendary} &&
                  god.value("branded", nlohmann::json::array()).empty(),
              "a god slate takes a Legendary talent once");
    }
    inventory.addSlate(inventory.newSlate("Nether King's Divinity", {}, {}, "Banishment"));
    const QStringList kingActions = inventory.slateActionsForTest(4), godActions = inventory.slateActionsForTest(0);
    check(bag["slates"][4].value("divinity", "") == "Banishment" && kingActions.contains("Rotate") && !kingActions.contains("Flip") &&
              godActions.contains("Rotate") && godActions.contains("Shape: Z"),
          "a Nether King slate turns and never flips; a god slate turns, flips and reshapes");
    {   // Keys for the selected slate: R turns, F flips, Delete takes it off the board.
        auto press = [&](Qt::Key k) {
            for (QShortcut* shortcut : inventory.findChildren<QShortcut*>())
                if (shortcut->key() == QKeySequence(k)) emit shortcut->activated();
        };
        inventory.slateAction(1, "Shape: L");   // a T looks the same flipped
        inventory.selectSlateForTest(1);
        const int turn = bag["slates"][1].value("rotation", 0);
        press(Qt::Key_R);
        const bool turned = bag["slates"][1].value("rotation", 0) == (turn + 1) % 4;
        const bool flipped = bag["slates"][1].value("flip", false);
        press(Qt::Key_F);
        const bool flips = bag["slates"][1].value("flip", false) != flipped;
        press(Qt::Key_Delete);
        check(turned && flips && !bag["slates"][1].contains("cell"), "R turns, F flips and Delete takes the selected slate off the board");
    }
    const std::size_t before = bag["slates"].size();
    check(inventory.slateAction(4, "Delete") && bag["slates"].size() == before - 1, "Delete removes a slate");
    QDialog* add = inventory.addSlateDialog();
    auto* kinds = add ? add->findChild<QListWidget*>("slateTypes") : nullptr;
    auto* craft = add ? add->findChild<QPushButton*>("craftSlate") : nullptr;
    check(kinds && craft && kinds->count() == 9, "Add Slate lists god slates and the named slates (no custom affixes)");
    if (kinds && craft) {
        for (int i = 0; i < kinds->count(); ++i)
            if (kinds->item(i)->text() == "Fallen Starlight") kinds->setCurrentRow(i);
        craft->click();
        check(bag["slates"].back().value("slate", "") == "Fallen Starlight" && !bag["slates"].back().contains("cell"),
              "Craft in Add Slate puts the chosen slate in the inventory");
        if (inventory.crafterForTest()) inventory.crafterForTest()->hide();
    }
    if (const QString shot = qEnvironmentVariable("TOB_SLATECARD_SHOT"); !shot.isEmpty()) {
        const QString base = shot.left(shot.lastIndexOf('.'));
        inventory.resize(1400, 900);
        inventory.show();
        QApplication::processEvents();
        inventory.grab().save(base + "_inventory.png");
        inventory.hide();
        if (QDialog* look = inventory.addSlateDialog()) {
            look->show();
            QApplication::processEvents();
            look->grab().save(base + "_addslate.png");
            look->close();
        }
    }
}

// R on a Nether King slate (issue #52): about the board centre, so from anchor to anchor, and while dragged.
void checkNetherKingTurns(const CraftData& data) {
    auto king = [](const char* divinity, int col, int row) {
        return nlohmann::json{{"name", "Nether King's Divinity"}, {"kind", "netherking"}, {"slate", "Nether King's Divinity"},
                              {"shape", "Nether King"}, {"divinity", divinity}, {"rotation", 0}, {"cell", {col, row}},
                              {"fixed", nlohmann::json::array()}, {"branded", {"+18% damage", "+9% damage", "+9% damage"}}};
    };
    auto at = [](const nlohmann::json& s, int col, int row, int turns) {
        return s["cell"] == nlohmann::json{col, row} && s.value("rotation", 0) == turns && !s.contains("unsettled");
    };
    nlohmann::json build = {{"slates", {king("Judgment", 1, 4)}}};
    SlateEditor editor(data.slates);
    editor.setBuild(&build);
    const nlohmann::json& s = build["slates"][0];
    bool round = editor.slateAction(0, "Rotate") && at(s, 1, 1, 1);
    round = round && editor.slateAction(0, "Rotate") && at(s, 4, 1, 2);
    round = round && editor.slateAction(0, "Rotate") && at(s, 4, 4, 3);
    round = round && editor.slateAction(0, "Rotate") && at(s, 1, 4, 0);
    check(round, "Judgment turns from anchor to anchor and back, always on the board");
    build = {{"slates", {king("Judgment", 2, 5)}}};
    editor.setBuild(&build);
    check(editor.slateAction(0, "Rotate") && at(build["slates"][0], 0, 2, 1), "Judgment off its anchors turns about the board centre");
    // Dragged from off the board: R turns it on the way; an anchor cell still gives its own turn.
    auto drop = [&](int col, int row) {
        build = {{"slates", {king("Judgment", 2, 5)}}};
        editor.setBuild(&build);
        editor.resize(1300, 820);
        editor.show();
        QApplication::processEvents();
        editor.dragStartForTest(0, editor.boardCellCentreForTest({2, 5}), std::pair{0, 0});
        editor.dragTurnForTest(false);
        editor.dragMoveForTest(editor.boardCellCentreForTest({col, row}));
        editor.dragEndForTest(true);
        QApplication::processEvents();
        editor.hide();
        return build["slates"][0];
    };
    const nlohmann::json off = drop(2, 2), anchored = drop(4, 1);
    check(off["cell"] == nlohmann::json{2, 2} && off.value("rotation", 0) == 1 && anchored["cell"] == nlohmann::json{4, 1} &&
              anchored.value("rotation", 0) == 2,
          "R turns a dragged Judgment; an anchor cell gives its own turn");
    build = {{"slates", {king("Contamination", 2, 2)}}};
    editor.setBuild(&build);
    check(!editor.slateAction(0, "Rotate") && !editor.slateAction(0, "Flip"), "Contamination neither turns nor flips");
}

// Sparks (up) copies the bottom mod of the slate above; Prairie copies every neighbour; no core talents.
void checkCopyingSlates(const Selftest& self) {
    const CraftData& data = self.data;
    auto legendaryAt = [](const char* name, int col, int row, nlohmann::json mods) {
        return nlohmann::json{{"name", name}, {"kind", "legendary"}, {"shape", "Box"}, {"rotation", 0},
                              {"cell", {col, row}}, {"mods", mods}, {"lines", nlohmann::json::array()}};
    };
    nlohmann::json copies = {{"slates", nlohmann::json::array()}};
    copies["slates"].push_back(legendaryAt("Above", 2, 0, {{{"kind", "medium"}, {"text", "+18% damage"}},
                                                          {{"kind", "micro"}, {"text", "+9% damage"}}}));
    copies["slates"].push_back({{"name", "Sparks"}, {"kind", "sparks"}, {"side", "Up"}, {"shape", "Box"},
                                {"rotation", 0}, {"cell", {2, 2}}});
    copies["slates"].push_back(legendaryAt("Below", 2, 4, {{{"kind", "micro"}, {"text", "+3% Cast Speed"}}}));
    SlateEditor copyEditor(data.slates);
    copyEditor.setBuild(&copies);
    check(copies["slates"][1]["lines"] == nlohmann::json{"+9% damage"}, "Sparks copies the bottom mod above it");
    copies["slates"][1]["side"] = "All";
    copyEditor.setBuild(&copies);
    check(copies["slates"][1]["lines"].size() == 2, "Prairie copies the slates on every side");
    copies["slates"][0]["mods"].push_back({{"kind", "core"}, {"text", "+2 Max Spell Burst"}, {"name", "Beacon"}});
    copyEditor.setBuild(&copies);
    check(copies["slates"][1]["lines"] == nlohmann::json{"+3% Cast Speed"}, "a core talent is not copied");

    // Space Rift (left variant) copies Medium, Legendary Medium and Ultimate Nether King talents from its left;
    // Residence of Stars only Medium talents.
    nlohmann::json rift = {{"slates", nlohmann::json::array()}};
    rift["slates"].push_back(legendaryAt("Left", 1, 2, {{{"kind", "medium"}, {"text", "+18% damage"}},
                                                      {{"kind", "micro"}, {"text", "+9% damage"}},
                                                      {{"kind", "legendary"}, {"text", "+30% damage"}},
                                                      {{"kind", "core"}, {"text", "+1 Max Spell Burst"},
                                                       {"name", "Ultimate Nether King Talent Node"}}}));
    rift["slates"].push_back({{"name", "Space Rift"}, {"kind", "sparks"}, {"side", "RiftLeft"}, {"shape", "Space Rift"},
                              {"rotation", 0}, {"cell", {3, 0}}});
    SlateEditor riftEditor(data.slates);
    riftEditor.setBuild(&rift);
    check(rift["slates"][1]["lines"] == nlohmann::json({"+18% damage", "+30% damage", "+1 Max Spell Burst"}),
          "Space Rift copies Medium, Legendary Medium and Ultimate Nether King talents");
    {   // A Space Rift cannot be rotated (owner): R does nothing, and a turned one from an older file is upright.
        nlohmann::json turned = rift;
        turned["slates"][1]["rotation"] = 1;
        SlateEditor turnEditor(data.slates);
        turnEditor.setBuild(&turned);
        const bool turnBox = turnEditor.slateActionsForTest(1).contains("Rotate");
        check(!turnBox && turned["slates"][1].value("rotation", 0) == 0 &&
                  turned["slates"][1]["lines"] == nlohmann::json({"+18% damage", "+30% damage", "+1 Max Spell Burst"}),
              "a Space Rift is never turned");
    }
    rift["slates"][1]["side"] = "RiftRight";
    riftEditor.setBuild(&rift);
    check(rift["slates"][1]["lines"].empty(), "the right-side Space Rift ignores a slate on its left");
    rift["slates"][1]["side"] = "Residence";
    rift["slates"][1]["shape"] = "1x1";
    rift["slates"][1]["cell"] = {3, 2};
    riftEditor.setBuild(&rift);
    check(rift["slates"][1]["lines"] == nlohmann::json({"+18% damage"}), "Residence of Stars copies only Medium talents");

    // Nether King's Divinity (owner). Judgment from its (1,4) anchor: Offspring at (1,1) and (4,1); its lines
    // cross (1,3), (1,2), (2,1), (3,1). +40% plus Effect Increase Multipliers (+5% fixed, +10% Brand at -30% =
    // 7%) = +52% on the slates there; % values keep one decimal, whole numbers round half up.
    auto oneByOne = [](const char* name, int col, int row, const char* line) {
        return nlohmann::json{{"name", name}, {"kind", "custom"}, {"shape", "1x1"}, {"rotation", 0}, {"cell", {col, row}},
                              {"lines", {line}}};
    };
    auto netherKing = [](const char* divinity, int col, int row, int rotation, nlohmann::json fixed, nlohmann::json branded) {
        return nlohmann::json{{"name", "Nether King"}, {"kind", "netherking"}, {"slate", "Nether King's Divinity"},
                              {"shape", "Nether King"}, {"divinity", divinity}, {"rotation", rotation}, {"cell", {col, row}},
                              {"effect", "Indomitable"}, {"fixed", fixed}, {"branded", branded}};
    };
    nlohmann::json judgment = {{"slates", nlohmann::json::array()}};
    judgment["slates"].push_back(netherKing(
        "Judgment", 1, 4, 0, {"When Judgment is active, +5% Effect Increase Multiplier for Divinity Slate along the connecting line"},
        {"+18% damage", "+1 to All Skills' Levels",
         "When Judgment is active, +10% Effect Increase Multiplier for Non-Legendary Divinity Slate along the connecting line"}));
    judgment["slates"].push_back(oneByOne("On line 1", 1, 3, "+10% damage"));
    judgment["slates"].push_back(oneByOne("On line 2", 2, 1, "+1 Max Focus Blessing Stacks"));
    judgment["slates"].push_back({{"name", "Prairie"}, {"kind", "sparks"}, {"slate", "When Sparks Set the Prairie Ablaze"},
                                  {"side", "All"}, {"shape", "1x1"}, {"rotation", 0}, {"cell", {3, 1}}});
    judgment["slates"].push_back(oneByOne("Off the lines", 5, 2, "+10% damage"));
    SlateEditor judge(data.slates);
    judge.setBuild(&judgment);
    const auto& js = judgment["slates"];
    {
        nlohmann::json alone = judgment;   // without the Prairie copying the +10% Brand
        alone["slates"].erase(3);
        SlateEditor editor(data.slates);
        editor.setBuild(&alone);
        check(alone["slates"][1].value("effective_lines", nlohmann::json()) == nlohmann::json{"+15.2% damage"},
              "Judgment: +52% on a slate on its line");
    }
    check(js[1].value("effective_lines", nlohmann::json()) == nlohmann::json{"+15.9% damage"},
          "Prairie copying the +10% Effect Increase Multiplier adds 7% more: +59% (owner's test)");
    {
        nlohmann::json speed = judgment;   // the Brand beside the Prairie is +6% Cast Speed
        speed["slates"][0]["branded"][2] = "+6% Cast Speed";
        SlateEditor editor(data.slates);
        editor.setBuild(&speed);
        const auto has = [](const nlohmann::json& slate, const char* line) {
            return std::find(slate["lines"].begin(), slate["lines"].end(), line) != slate["lines"].end();
        };
        check(has(speed["slates"][0], "+4.2% Cast Speed") && has(speed["slates"][3], "+6% Cast Speed"),
              "Judgment's own Brand is at -30%, Prairie's copy of it at full effect (owner's sheet)");
    }
    check(std::ranges::any_of(js[3]["lines"], [](const auto& l) { return l.template get<std::string>().find("+10% Effect Increase") != std::string::npos; }),
          "Prairie's copy still reads +10%, as in game");
    check(js[2].value("effective_lines", nlohmann::json()) == nlohmann::json{"+2 Max Focus Blessing Stacks"},
          "Judgment: a whole number rounds half up (1.52 -> 2)");
    checkJudgmentScaling(js);
    {   // A Space Rift beside the Source copies its Brand, never the Fixed nodes, which sit on no cell (owner).
        nlohmann::json withRift = judgment;
        withRift["slates"].erase(1);
        withRift["slates"][0]["fixed"] = {"+12% additional damage for you and your Minions"};   // Ultimate
        withRift["slates"][0]["branded"] = {"+18% damage", "+9% damage", "+9% damage"};          // Medium first
        withRift["slates"].push_back({{"name", "Space Rift"}, {"kind", "sparks"}, {"side", "RiftLeft"}, {"shape", "1x1"},
                                      {"rotation", 0}, {"cell", {2, 4}}});
        SlateEditor riftJudge(data.slates);
        riftJudge.setBuild(&withRift);
        const auto& copied = withRift["slates"].back()["lines"];
        check(copied == nlohmann::json{"+18% damage"}, "a copier takes the touched cell's Brand, never the Fixed nodes");
    }
    check(std::find(js[3]["lines"].begin(), js[3]["lines"].end(), "+1 Max Focus Blessing Stacks") != js[3]["lines"].end(),
          "Prairie copies a Judgment-boosted slate at its base value (owner)");
    check(!js[4].contains("effective_lines"), "a slate off Judgment's lines is unchanged");
    {   // Fixed and Brand nodes come from their own parts of the pool (owner): the +5% multiplier is Fixed
        // only, the +10% ones Brand only. Two Fixed and three Brand drop-downs.
        const QString fixedOnly = "When Judgment is active, +5% Effect Increase Multiplier for Divinity Slate along the connecting line";
        const QString brandOnly =
            "When Judgment is active, +10% Effect Increase Multiplier for Non-Legendary Divinity Slate along the connecting line";
        judge.selectSlateForTest(0);
        judge.openCrafter();
        judge.craftSelectForTest(0);   // Fixed 1
        const QStringList fixedSlot = judge.craftOptionsForTest();
        judge.craftSelectForTest(2);   // Brand 1
        const QStringList brandSlot = judge.craftOptionsForTest();
        judge.crafterForTest()->hide();
        check(fixedSlot.contains(fixedOnly) && !fixedSlot.contains(brandOnly) && brandSlot.contains(brandOnly) && !brandSlot.contains(fixedOnly),
              "Nether King Fixed and Brand nodes are offered only in their own slots");
    }
    {   // A Fixed node can be chosen before any Brand is inscribed (owner).
        nlohmann::json empty = {{"slates", {netherKing("Judgment", 1, 4, 0, nlohmann::json::array(), nlohmann::json::array())}}};
        empty["slates"][0].erase("cell");   // not on the board yet
        SlateEditor editor(data.slates);
        editor.setBuild(&empty);
        editor.selectSlateForTest(0);
        editor.openCrafter();
        editor.craftSelectForTest(0);   // Fixed 1
        editor.craftPickForTest("+32% Deterioration Damage");
        editor.crafterForTest()->hide();
        check(empty["slates"][0].value("fixed", nlohmann::json()) == nlohmann::json{"+32% Deterioration Damage"},
              "a Fixed node can be chosen before any Brand, on or off the board");
    }
    check(std::find(js[0]["lines"].begin(), js[0]["lines"].end(), "+12.6% damage") != js[0]["lines"].end(),
          "Judgment's own Brands at -30% (18% -> 12.6%)");
    if (const char* shot = env("TOB_NK_SHOT")) {
        judge.resize(1400, 900);
        judge.show();
        QApplication::processEvents();
        judge.grab().save(shot);
        judge.resize(900, 560);   // the board shrinks with the window
        QApplication::processEvents();
        judge.grab().save(QString(shot).replace(".png", "_small.png"));
        QPalette dark = judge.palette();   // the app's dark mode background and text
        dark.setColor(QPalette::Window, QColor(37, 37, 38));
        dark.setColor(QPalette::WindowText, QColor(220, 220, 220));
        judge.setPalette(dark);
        judge.setAutoFillBackground(true);
        QApplication::processEvents();
        judge.grab().save(QString(shot).replace(".png", "_dark.png"));
        judge.hide();
    }
    judgment["slates"][0]["branded"].erase(2);   // two Brands: one Offspring, Nether King's Authority inactive
    judge.setBuild(&judgment);
    check(!judgment["slates"][1].contains("effective_lines") && SlateEditor::shapeCells("1x1", 0, {0, 0}).size() == 1 &&
              judgment["slates"][0].value("status", "").find("inactive") != std::string::npos,
          "Judgment is inactive until all three Brands are inscribed");

    // Contamination: a vertical strip around the Source; every touching slate gets its own copy of the Brands
    // at -88% (18% -> 2.2%, 9% -> 1.1%).
    nlohmann::json contamination = {{"slates", nlohmann::json::array()}};
    contamination["slates"].push_back(netherKing("Contamination", 2, 2, 0, nlohmann::json::array(),
                                                 {"+18% damage", "+9% damage", "+18% damage"}));
    contamination["slates"].push_back(oneByOne("Right of the Source", 3, 2, "+5% damage"));
    contamination["slates"].push_back(oneByOne("Right of Offspring 1", 3, 3, "+5% damage"));
    contamination["slates"].push_back(oneByOne("Not touching", 5, 2, "+5% damage"));
    SlateEditor contaminate(data.slates);
    contaminate.setBuild(&contamination);
    const nlohmann::json projected = {"+5% damage", "+2.2% damage", "+1.1% damage", "+2.2% damage"};
    check(contamination["slates"][1].value("effective_lines", nlohmann::json()) == projected &&
              contamination["slates"][2].value("effective_lines", nlohmann::json()) == projected,
          "Contamination: each touching slate gets its own copy at -88%");
    check(!contamination["slates"][3].contains("effective_lines"), "Contamination skips slates that do not touch it");
    // A copying slate touching it gets the projection too (owner, in game: Prairie shows the Brands at -88%).
    contamination["slates"].push_back({{"name", "Prairie"}, {"kind", "sparks"}, {"slate", "When Sparks Set the Prairie Ablaze"},
                                       {"side", "All"}, {"shape", "1x1"}, {"rotation", 0}, {"cell", {1, 2}}});
    contaminate.setBuild(&contamination);
    {
        nlohmann::json prairie = contamination["slates"][4]["lines"];
        for (const char* l : {"+2.2% damage", "+1.1% damage", "+2.2% damage"}) prairie.push_back(l);
        check(contamination["slates"][4].value("effective_lines", nlohmann::json()) == prairie,
              "Contamination projects onto a copying slate");
    }

    // Banishment: a Source dropped on an anchor takes its direction; elsewhere the direction stays. Its effect
    // needs 3 touching and 3 non-touching slates.
    nlohmann::json banish = {{"slates", nlohmann::json::array()}};
    banish["slates"].push_back(netherKing("Banishment", 3, 5, 0, nlohmann::json::array(),
                                          {"+18% damage", "+9% damage", "+18% damage"}));
    SlateEditor banisher(data.slates);
    banisher.setBuild(&banish);
    // Dropped by its Source (the cell grabbed).
    banisher.placeSlate(0, {0, 3}, std::pair{0, 0});   // an anchor: down-right
    check(banish["slates"][0].value("rotation", -1) == 1, "Banishment on the (0,3) anchor turns down-right");
    banisher.placeSlate(0, {1, 2}, std::pair{0, 0});   // not an anchor: keeps down-right, cells (1,2), (2,3), (3,4)
    check(banish["slates"][0].value("rotation", -1) == 1 &&
              banish["slates"][0].value("cell", std::vector<int>{}) == std::vector<int>{1, 2},
          "Banishment off the anchors keeps its direction");
    banisher.placeSlate(0, {0, 3}, std::pair{0, 0});
    for (auto [col, row] : {std::pair{0, 2}, {1, 3}, {3, 5}, {2, 0}, {3, 0}, {5, 2}})
        banish["slates"].push_back(oneByOne("Neighbour", col, row, "+1% damage"));
    banisher.setBuild(&banish);
    const auto lines = banish["slates"][0]["lines"];
    check(std::find(lines.begin(), lines.end(), "+10% additional damage and Minion Damage while this effect is ready or triggered") !=
              lines.end(),
          "Banishment: Indomitable applies with 3 touching and 3 non-touching slates");
    banish["slates"].erase(6);   // (5,2) gone: 2 non-touching
    banisher.setBuild(&banish);
    const auto fewer = banish["slates"][0]["lines"];
    check(std::find(fewer.begin(), fewer.end(), "+10% additional damage and Minion Damage while this effect is ready or triggered") ==
              fewer.end(),
          "Banishment's effect is off with fewer than 3 non-touching slates");

    // One Nether King's Divinity per board (owner).
    nlohmann::json two = {{"slates", {netherKing("Judgment", 1, 4, 0, nlohmann::json::array(), nlohmann::json::array()),
                                      netherKing("Banishment", 3, 5, 0, nlohmann::json::array(), nlohmann::json::array())}}};
    const QStringList capIssues = SlateEditor::problems(two);
    check(std::any_of(capIssues.begin(), capIssues.end(), [](const QString& s) { return s.contains("at most 1"); }),
          "a board holds one Nether King's Divinity");

    // A click only selects; a drop places, and one on another slate lands but is not counted until moved clear.
    nlohmann::json place = {{"slates", nlohmann::json::array()}};
    place["slates"].push_back({{"name", "A"}, {"kind", "custom"}, {"shape", "Box"}, {"rotation", 0}, {"cell", {2, 2}},
                               {"lines", nlohmann::json::array()}});
    place["slates"].push_back({{"name", "B"}, {"kind", "custom"}, {"shape", "Box"}, {"rotation", 0},
                               {"lines", nlohmann::json::array()}});
    SlateEditor placer(data.slates);
    placer.setBuild(&place);
    placer.selectSlateForTest(1);
    for (QToolButton* b : placer.findChildren<QToolButton*>())
        if (b->property("col").isValid() && b->property("col").toInt() == 1 && b->property("row").toInt() == 2) {
            QMouseEvent press(QEvent::MouseButtonPress, QPointF(5, 5), b->mapToGlobal(QPointF(5, 5)), Qt::LeftButton,
                              Qt::LeftButton, Qt::NoModifier);
            QMouseEvent release(QEvent::MouseButtonRelease, QPointF(5, 5), b->mapToGlobal(QPointF(5, 5)), Qt::LeftButton,
                                Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(b, &press);
            QApplication::sendEvent(b, &release);
        }
    check(!place["slates"][1].contains("cell"), "a click on the board only selects");
    placer.placeSlate(1, {1, 2}, std::pair{0, 0});
    check(place["slates"][1].value("cell", std::vector<int>{}) == std::vector<int>{1, 2} && place["slates"][1].contains("unsettled") &&
              !place["slates"][0].contains("unsettled"),
          "a slate dropped on another lands there; the one already counted keeps counting");
    placer.placeSlate(1, {4, 2}, std::pair{0, 0});
    check(place["slates"][1].value("cell", std::vector<int>{}) == std::vector<int>{4, 2} && !place["slates"][1].contains("unsettled"),
          "moved clear, it counts");
    if (const char* shot = env("TOB_SLATE_SHOT")) {
        copies["slates"].push_back({{"name", "L slate"}, {"kind", "custom"}, {"shape", "L"}, {"rotation", 1},
                                    {"cell", {0, 2}}, {"lines", {"+9% damage"}}});
        copyEditor.setBuild(&copies);
        copyEditor.resize(1200, 700);
        copyEditor.show();
        QApplication::processEvents();
        copyEditor.grab().save(shot);
    }
}

} // namespace

void selftestSlates(const Selftest& self) {
    checkSlateDuplicate(self.data);
    checkPicture(!slateImage("", "Goddess of Knowledge", "S", false).isNull() && !slateImage("Pedigree of Gods", "", "", false).isNull(),
                 "god and named slates have their pictures");
    checkSlateDpsSearch(self);
    checkSlateHoverCards(self);
    checkOwnSlates(self);
    checkSlateBoard(self);
    checkSlateIcons(self);
    checkPedigreeTurns(self.data);
    checkSlateInventory(self);
    checkNetherKingTurns(self.data);
    checkCopyingSlates(self);
    checkSlateBatchDelete(self.data);
    checkSparksCopiesNetherKing(self.data);
    checkPerSlateCount(self.data);
    checkNetherKingCraftCounts(self.data);
    checkSlateInventoryDps(self.game, self.data, readJson(self.dataDir / "builds" / "Mia_Sage_2.json"));
}
