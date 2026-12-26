// The window check's netherrealm area: the Netherrealm tab, by hand and following the game's log.
#include "window_check.h"

#include "GameLogWatcher.h"
#include "MainWindow.h"
#include "MapLog.h"
#include "MobTable.h"
#include "NetherrealmPage.h"
#include "NetherrealmPanel.h"
#include "VoidChartWindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QTabWidget>
#include <QToolButton>
#include <QMouseEvent>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace {

struct Tab {
    NetherrealmPage* page;
    QCheckBox* follow;
    QComboBox* timemark;
    QPushButton* clear;
};

void byHand(const Tab& tab, const windowcheck::Check& check, QStringList& lines) {
    tab.follow->setChecked(false);
    tab.clear->click();
    tab.timemark->setCurrentText("TM8");
    tab.page->calculate();
    const tob::MapReport bare = tab.page->report();
    check(bare.town.dps > 0.0 && std::abs(bare.map.dps / bare.town.dps - 1.0) < 1e-9 && tab.page->rows(false).filter("Resistance").isEmpty() &&
              tab.page->rows(false).size() < tab.page->rows(true).size(),
          "Netherrealm: a map without affixes leaves the DPS as it is in town; only the monsters' level tells");
    check(bare.town.dps <= bare.town.uncappedDps && bare.town.dps <= 15e12, "Netherrealm: DPS is shown with the game's damage cap");
    tab.page->setSlot(NetherrealmPage::kFirstCompass, "Sinful Plunder Compass");
    tab.page->setSlot(NetherrealmPage::kFirstCompass + 1, "Novel Compass");
    tab.page->calculate();
    const tob::MapReport with = tab.page->report();
    check(tab.page->slotNames() == QStringList{"Sinful Plunder Compass", "Novel Compass"} && tab.page->affixes().isEmpty() &&
              std::abs(with.map.uncappedDps / bare.map.uncappedDps - 0.7) < 1e-6 && std::abs(with.lifeFactor - 1.1) < 1e-9,
          "Netherrealm: Compasses in their slots give -30% damage and +10% monster Life");
    tab.page->addAffix("Rare monsters gain 50% Damage Avoidance Chance for 4 s when entering the Low Life status for the first time.");
    tab.page->addAffix("-26% additional player Armor");
    tab.page->calculate();
    lines << "     Netherrealm, by hand: " + tab.page->affixes().join("; ") + "; changes: " + tab.page->rows(false).join("; ");
    check(tab.page->affixes().first() == "!Rare monsters gain 50% Damage Avoidance Chance for 4 s when entering the Low Life status for the first time. | Not counted" && tab.page->affixes().last().contains("toughness"),
          "Netherrealm: an affix the calculation lacks says so, a dangerous one is marked");
    // The lists behind the slots and Add affix, by keyboard.
    auto pick = [&](QAbstractButton* button, const QString& typed) {
        button->click();
        for (PickPopup* popup : tab.page->findChildren<PickPopup*>()) {
            if (!popup->isVisible()) continue;   // an earlier one, not deleted yet
            auto* search = popup->findChild<QLineEdit*>();
            search->setText(typed);
            // Dev: TOB_NETHERREALM_SHOT=<png> saves each list too.
            if (const QString shot = qEnvironmentVariable("TOB_NETHERREALM_SHOT"); !shot.isEmpty()) {
                windowcheck::wait(100);
                popup->grab().save(shot + "." + typed.section(' ', 0, 0) + ".png");
            }
            emit search->returnPressed();
            windowcheck::wait(50);
        }
    };
    const QList<SlotTile*> tiles = tab.page->findChildren<SlotTile*>();
    tab.timemark->setCurrentText("Profound TM8");   // TM8 takes no Probe
    pick(tiles[0], "probe");
    pick(tiles[4], "monster life");
    pick(tab.page->findChild<QPushButton*>("netherrealmAdd"), "Monsters deal 7% more of something new");
    lines << "     Netherrealm, picked: " + tab.page->slotNames().join(", ") + "; " + tab.page->affixes().last();
    check(tab.page->slotNames().size() == 4 && tab.page->slotNames().first().contains("Probe") && tab.page->affixes().size() == 3 &&
              tab.page->affixes().last().startsWith("Monsters deal 7% more of something new | ") && std::ranges::none_of(tab.page->findChildren<PickPopup*>(), [](const PickPopup* p) { return p->isVisible(); }),
          "Netherrealm: a Probe, a Compass and a typed affix are taken from their lists, which then close");
    // The game's slots and rules (owner, 2026-12-25).
    using P = NetherrealmPage;
    tab.clear->click();
    tab.page->setSlot(P::kSeason, "Flourishing Profound Probe");
    tab.page->setSlot(P::kSeason, "Mercury Shackles");
    tab.page->setSlot(P::kFirstCompass, "Flourishing Profound Probe");
    tab.page->setSlot(P::kProbe, "Outlaw Compass");
    check(tab.page->slotNames().isEmpty() && !tiles[P::kSeason]->isEnabled() && tiles.size() == P::kSlots,
          "Netherrealm: one Probe slot, the season's Compass slot locked, four Compass slots");
    // Which Probe goes where (owner, 2026-12-25).
    auto probeOn = [&](const char* mark, const char* probe) {
        tab.timemark->setCurrentText(mark);
        tab.page->setSlot(P::kProbe, {});
        tab.page->setSlot(P::kProbe, probe);
        return !tab.page->slotNames().isEmpty() && tiles[P::kProbe]->isEnabled();
    };
    const char *const profound = "Flourishing Profound Probe", *const deep = "Flourishing Deep Space Probe";
    check(probeOn("Profound TM8", profound) && !probeOn("Profound TM8", deep) && probeOn("Deep Space", deep) && !probeOn("Deep Space", profound) &&
              !probeOn("TM8", profound) && !probeOn("TM8-2", deep) && !probeOn("TM1", profound) && !tiles[P::kProbe]->isEnabled(),
          "Netherrealm: Profound Probes go into Profound maps, Deep Space ones into Deep Space, none into TM8 and below");
    probeOn("Profound TM8", profound);
    tab.timemark->setCurrentText("Deep Space");
    check(tab.page->slotNames().isEmpty() && tiles[P::kProbe]->isEnabled(), "Netherrealm: a Probe comes off when the Timemark no longer takes it");
    tab.page->setSlot(P::kFirstCompass, "Bounty Outlaw Compass");
    tab.page->setSlot(P::kFirstCompass + 1, "Alert Outlaw Compass");
    pick(tiles[P::kFirstCompass + 1], "outlaw");   // greyed: nothing to take
    for (PickPopup* popup : tab.page->findChildren<PickPopup*>()) popup->close();
    tab.page->setSlot(P::kFirstCompass + 1, "Bounty Outlaw Compass");
    check(tab.page->slotNames() == QStringList{"Bounty Outlaw Compass"}, "Netherrealm: no Compass twice, and one of an activity");
    tab.page->setSlot(P::kFirstCompass, "Alert Outlaw Compass");
    tab.page->setSlot(P::kFirstCompass + 1, "Sinful Plunder Compass");
    tab.page->setSlot(P::kFirstCompass + 2, "Sinful Plunder Compass (Artifact)");
    tab.page->setSlot(P::kFirstCompass + 3, "Sinful Plunder Compass");
    check(tab.page->slotNames() == QStringList{"Alert Outlaw Compass", "Sinful Plunder Compass", "Sinful Plunder Compass (Artifact)"},
          "Netherrealm: a slot's own Compass may change to another of its activity, and general ones go together");
    tab.clear->click();
    const QStringList trials{"War Compass", "Might Compass", "Mystery Treasure Gods Compass", "Flourishing Gods Compass"};
    for (int i = 0; i < 4; ++i) tab.page->setSlot(P::kFirstCompass + i, trials[i]);
    check(tab.page->slotNames() == trials, "Netherrealm: Compasses of the gods' trials go together (owner, 2026-12-25)");
    tab.clear->click();
    check(tab.page->affixes().isEmpty() && tab.page->slotNames().isEmpty(), "Netherrealm: Clear empties the map");
}

// The game writes a block's fields in another order each time it is started (MapLog.h): a map must read the same in each.
bool sameInAnyOrder(const QByteArray& log) {
    std::vector<std::string> lines;
    for (QByteArray line : log.split('\n')) lines.push_back(line.replace("\r", "").toStdString());
    auto read = [](const std::vector<std::string>& given) {
        gamelog::MapReader reader;
        std::optional<gamelog::MapEntry> map;
        for (const std::string& line : given)
            if (auto area = reader.feed(line); area && !area->town) map = area;
        return map;
    };
    const auto map = read(lines);
    if (!map || map->modifiers.empty()) return false;
    // The flat blocks: runs of lines from one "[...]" line to the next, a "|" line going with the field above it.
    for (int turn = 1; turn <= 4; ++turn) {
        std::vector<std::string> turned;
        std::vector<std::string> fields;
        auto flush = [&] {
            if (!fields.empty()) std::rotate(fields.begin(), fields.begin() + turn % static_cast<int>(fields.size()), fields.end());
            for (const std::string& f : fields)
                for (const QByteArray& line : QByteArray::fromStdString(f).split('\n')) turned.push_back(line.toStdString());
            fields.clear();
        };
        bool flat = false;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const std::string& line = lines[i];
            if (line.starts_with("[") || line.empty()) {
                flush();
                flat = i + 1 < lines.size() && lines[i + 1].starts_with("+") && !lines[i + 1].starts_with("+b");
                turned.push_back(line);
            } else if (flat && line.starts_with("+")) {
                fields.push_back(line);
            } else if (flat && !fields.empty()) {
                fields.back() += "\n" + line;
            } else if (turn % 2 == 1 && i + 1 < lines.size() && line.find("+value [") != std::string::npos && lines[i + 1].find("| +KeyType [") != std::string::npos) {
                // "+2+value [2000]", "| +KeyType [SpAreaId]" as "+2+KeyType [SpAreaId]", "| +value [2000]"
                const std::string& next = lines[i + 1];
                turned.push_back(line.substr(0, line.find("+value [")) + next.substr(next.find("+KeyType [")));
                turned.push_back(next.substr(0, next.find("+KeyType [")) + line.substr(line.find("+value [")));
                ++i;
            } else {
                turned.push_back(line);
            }
        }
        flush();
        if (turned == lines) return false;
        const auto again = read(turned);
        if (!again || again->plane != map->plane || again->timemark != map->timemark || again->level != map->level ||
            !std::ranges::equal(again->modifiers, map->modifiers, [](const auto& a, const auto& b) { return a.id == b.id && a.text == b.text && a.danger == b.danger; }))
            return false;
    }
    return true;
}

// The Void Chart by hand and DPS by monster (owner, 2026-12-26).
void chartByHand(const Tab& tab, const windowcheck::Check& check, QStringList& lines) {
    NetherrealmPage& page = *tab.page;
    const tob::VoidChart& chart = page.chart();
    tab.follow->setChecked(false);
    tab.clear->click();
    page.setChart({});
    page.calculate();
    check(page.mobTable()->rows().size() == 1 && page.mobTable()->rows()[0].startsWith("Native | "), "DPS by monster: a map without activities has only its own monsters");
    const double native = page.report().mobs[0].uncapped[2];
    auto nodeWith = [&](const std::string& line) {
        for (const auto& c : chart.constellations())
            for (int id : c.nodes)
                if (std::ranges::count(chart.node(id)->lines, line)) return id;
        return 0;
    };
    VoidChartWindow* window = page.openChart();
    auto show = [&](int id) {
        window->showConstellation(chart.node(id)->chart);
        QApplication::processEvents();
        QMouseEvent press(QEvent::MouseButtonPress, window->board()->centreOf(id), window->board()->mapToGlobal(window->board()->centreOf(id)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(window->board(), &press);
    };
    const int vorax = nodeWith("In Netherrealm stages, -20% additional damage taken by Vorax-infected monsters");
    show(vorax);
    const std::size_t way = page.chartNodes().size();
    check(way > 1 && page.chartNodes().contains(vorax) && window->spent() == QString("%1/92 0/4").arg(way), "Void Chart: a click on a node activates it with the ones leading to it");
    page.calculate();
    const auto& mobs = page.report().mobs;
    lines << "     DPS by monster: " + page.mobTable()->rows().join("; ");
    check(page.activityKeys() == QStringList{"Vorax"} && mobs.size() == 2 && std::abs(mobs[1].uncapped[2] / native - 0.8) < 1e-6 && std::abs(mobs[0].uncapped[2] / native - 1.0) < 1e-6,
          "DPS by monster: a constellation with active nodes has its activity's row, with its lines on it alone");
    show(nodeWith("In Netherrealm stages, monsters take -20% additional damage"));
    page.calculate();
    check(window->spent().endsWith("2/4") && std::abs(page.report().mobs[1].uncapped[0] / page.report().mobs[0].uncapped[0] - 0.8) < 1e-6 &&
              std::abs(page.report().map.uncappedDps / page.report().town.uncappedDps - 0.8) < 1e-6 && page.findChild<QPushButton*>("netherrealmChart")->text().contains("-20%"),
          "Void Chart: -20% damage on every map counts in all of the tab's numbers");
    // Its card: what the node says, and where that counts.
    {
        VoidChartBoard* board = window->board();
        window->showConstellation(chart.node(vorax)->chart);
        const QPoint at = board->centreOf(vorax);
        QMouseEvent move(QEvent::MouseMove, at, board->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(board, &move);
        QStringList said;
        QWidget* card = nullptr;
        for (QWidget* top : QApplication::topLevelWidgets())
            if (top->objectName() == "voidChartCard" && top->isVisible()) card = top;
        if (card)
            for (const QLabel* l : card->findChildren<QLabel*>()) said << l->text();
        if (const QString shot = qEnvironmentVariable("TOB_NETHERREALM_SHOT"); card && !shot.isEmpty()) card->grab().save(shot + ".card.png");
        check(said.join("\n").contains("-20% additional damage taken by Vorax-infected monsters") && said.contains("Counts in the table by monster"), "Void Chart: pointing at a node shows its lines and whether they count");
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(board, &leave);
        check(!card || !card->isVisible(), "Void Chart: the card goes with the pointer");
    }
    page.addActivity("Cage");
    page.addActivity("Cage");
    page.addActivity("Nowhere");
    page.calculate();
    check(page.activityKeys() == QStringList{"Cage", "Vorax"} && page.mobTable()->rows().size() == 3 && page.mobTable()->findChildren<QToolButton*>().size() == 1,
          "DPS by monster: an activity can be added by hand, once, and has a cross");
    if (const QString shot = qEnvironmentVariable("TOB_NETHERREALM_SHOT"); !shot.isEmpty()) {
        window->showConstellation(chart.node(vorax)->chart);
        windowcheck::wait(200);
        window->grab().save(shot + ".chart.png");
        page.mobTable()->parentWidget()->grab().save(shot + ".hand.png");
    }
    page.mobTable()->findChildren<QToolButton*>().first()->click();
    windowcheck::wait(20);
    show(vorax);
    page.calculate();
    check(page.activityKeys() == QStringList{"Vorax"} && page.chartNodes().size() == way + 1, "Void Chart: a second click takes the node off, and the cross its activity");
    // Damage nodes the log has no line for: Overrealm's (-10%, the way to -30%), and Commodities' for maps with six base affixes.
    window->findChild<QPushButton*>("voidChartClear")->click();
    show(12134);
    show(10389);
    page.calculate();
    auto share = [&](int activity, int rank) {
        const auto& table = page.report().mobs;
        return activity < static_cast<int>(table.size()) ? table[activity].uncapped[rank] / table[0].uncapped[2] : 0.0;
    };
    // Bosses: -50% from a node on the way, that one with a map line.
    check(page.activityKeys() == QStringList{"Overrealm"} && std::abs(share(1, 2) - 0.9) < 1e-6 && std::abs(share(0, 3) - 0.5) < 1e-6,
          "Void Chart: Overrealm's damage nodes count on its monsters, and the boss node waits for six base affixes");
    for (int i = 0; i < 6; ++i) page.addAffix(page.knownAffixes()[i]);
    page.calculate();
    check(page.affixes().size() == 6 && std::abs(share(0, 3) - 0.25) < 1e-6 && std::abs(share(1, 3) / share(0, 3) - 0.9) < 1e-6,
          "Void Chart: with six base affixes the boss node halves the damage to bosses (" + QString::number(share(0, 3)) + ")");
    tab.clear->click();
    window->findChild<QPushButton*>("voidChartClear")->click();
    page.calculate();
    check(page.chartNodes().empty() && page.activityKeys().isEmpty() && !tab.follow->isChecked(), "Void Chart: Clear chart empties it");
    window->close();
}

// The owner's Singing Sand (tests/gamelog/netherrealm_map.log), written in two goes as the game does, then town again.
void following(MainWindow& w, const Tab& tab, const windowcheck::Check& check, QStringList& lines) {
    QString fixture;
    for (QDir dir(QCoreApplication::applicationDirPath()); fixture.isEmpty(); dir.cdUp()) {
        if (dir.exists("tests/gamelog/netherrealm_map.log")) fixture = dir.filePath("tests/gamelog/netherrealm_map.log");
        if (dir.isRoot()) break;
    }
    QFile source(fixture);
    check(w.gameLogWatcher() && source.open(QIODevice::ReadOnly), "Netherrealm: the fixture log is found");
    if (!w.gameLogWatcher() || !source.isOpen()) return;
    const QByteArray run = source.readAll();
    const qsizetype town = run.lastIndexOf("\n", run.size() - 2) + 1;   // the last line: back in town
    QDir settingsDir(qEnvironmentVariable("TOB_SETTINGS_DIR"));
    settingsDir.mkpath("maplog");
    QSettings settings;
    const QVariant folderBefore = settings.value("gameLogDir");
    settings.setValue("gameLogDir", settingsDir.filePath("maplog"));
    QFile log(settingsDir.filePath("maplog/UE_game.log"));
    log.open(QIODevice::WriteOnly | QIODevice::Truncate);
    auto write = [&](const QByteArray& text) {
        log.write(text);
        log.flush();
        w.gameLogWatcher()->poll();
    };
    write("[2026.12.25-07.00.00:000][  0]LogInit: started\n");
    tab.timemark->setCurrentText("TM1");
    tab.follow->setChecked(true);
    check(tab.page->statusText() == "Waiting for you to enter a map", "Netherrealm: Follow my game waits for a map");
    write(run.left(town / 2 + 7));   // in the middle of a line
    check(tab.page->affixes().isEmpty(), "Netherrealm: a map still being written waits");
    write(run.mid(town / 2 + 7, town - town / 2 - 7));
    tab.page->calculate();
    lines << "     Netherrealm, in game: " + tab.page->statusText() + "; " + tab.page->affixes().join("; ");
    check(tab.page->statusText() == "On the map: Glacial Abyss" && tab.timemark->currentText() == "TM8" &&
              tab.page->affixes().size() == 5 && tab.page->slotNames().isEmpty() && tab.page->affixes().last().startsWith("-30% additional Cold Damage for you | -30% damage"),
          "Netherrealm: entering a map in game shows its Timemark and modifiers");
    check(tab.page->report().map.defences.fireEhp.dotEhp < tab.page->report().town.defences.fireEhp.dotEhp * 0.51,
          "Netherrealm: the map's Affliction halves the damage over time survived");
    write(run.mid(town));
    check(tab.page->statusText() == "Your last map: Glacial Abyss" && tab.page->affixes().size() == 5,
          "Netherrealm: back in town the last map stays");
    tab.timemark->setCurrentText("TM7");
    check(!tab.follow->isChecked() && tab.page->statusText() == "Set by hand" && tab.page->affixes().size() == 5,
          "Netherrealm: a change by hand stops following");
    // A Profound TM8 map with a Compass and a Probe (the owner's, netherrealm_compass.log).
    QFile second(QFileInfo(fixture).dir().filePath("netherrealm_compass.log"));
    check(second.open(QIODevice::ReadOnly), "Netherrealm: the Compass fixture is found");
    const QByteArray compass = second.readAll();
    check(sameInAnyOrder(run) && sameInAnyOrder(compass), "Netherrealm: a map reads the same whatever order the game writes its fields in");
    write(compass);
    tab.follow->setChecked(true);
    tab.page->calculate();
    lines << "     Netherrealm, Compass and Probe: " + tab.page->slotNames().join(", ") + "; " + tab.page->affixes().join("; ");
    const auto& chart = tab.page->chart();
    lines << "     Netherrealm, Void Chart read: " + tab.page->findChild<QPushButton*>("netherrealmChart")->text() + "; " + tab.page->activityKeys().join(", ") + "; " + tab.page->mobTable()->rows().join("; ");
    check(!tab.page->chartNodes().empty() && chart.without(tab.page->chartNodes(), 0) == tab.page->chartNodes() && chart.cost(tab.page->chartNodes()).star <= chart.starTalents(),
          "Void Chart: read from the game's log, every node linked and no more than a character has");
    check(tab.page->activityKeys().contains("Tartarus") && tab.page->mobTable()->rows().size() == tab.page->activityKeys().size() + 1,
          "DPS by monster: the activities the log says are on the map have a row each");
    check(tab.timemark->currentText() == "Profound TM8" && tab.page->slotNames() == QStringList{"Flourishing Profound Probe", "Sinful Plunder Compass"} &&
              tab.page->affixes().size() == 6 && tab.page->affixes().filter(QRegularExpression("^!!")).size() == 2,
          "Netherrealm: the Compass and Probe used on a map are in their slots, and two of its six affixes red, as in game");
    // The owner's second one, with a screenshot of the game's own list (netherrealm_profound.log): its order and colours.
    QFile third(QFileInfo(fixture).dir().filePath("netherrealm_profound.log"));
    check(third.open(QIODevice::ReadOnly), "Netherrealm: the second Profound fixture is found");
    write(third.readAll());
    tab.page->calculate();
    lines << "     Netherrealm, second Profound map: " + tab.page->affixes().join("; ");
    const char* const inGame[] = {"!!When Magic and Rare monsters are defeated", "+25% Erosion Resistance Penetration", "!Upon being hit for the first time",
                                  "!Upon leaving the Full Life status, you take +25%", "!Upon leaving the Full Life status, you deal -23%", "+30% additional Fire Damage for monsters"};
    const QStringList listed = tab.page->affixes();
    bool same = listed.size() == 6;
    for (int i = 0; same && i < 6; ++i) same = listed[i].startsWith(inGame[i]);
    check(same, "Netherrealm: the affixes stand in the game's order, with its amber and red");
    // Dev: TOB_NETHERREALM_SHOT=<png> saves the tab as shown.
    if (const QString shot = qEnvironmentVariable("TOB_NETHERREALM_SHOT"); !shot.isEmpty()) {
        windowcheck::wait(200);
        tab.page->mobTable()->parentWidget()->grab().save(shot);
    }
    // A map with a game activity (netherrealm_tarot.log): its line is not an affix (owner).
    QFile fourth(QFileInfo(fixture).dir().filePath("netherrealm_tarot.log"));
    check(fourth.open(QIODevice::ReadOnly), "Netherrealm: the activity fixture is found");
    write(fourth.readAll());
    tab.page->calculate();
    lines << "     Netherrealm, map with Tarot cards: " + tab.page->affixes().join("; ");
    check(tab.page->affixes().size() == 6 && tab.page->affixes().filter("tarot", Qt::CaseInsensitive).isEmpty(),
          "Netherrealm: a game activity in the stage is not listed as an affix");
    const QStringList seen = QSettings().value("netherrealm/seen").toStringList();
    check(seen.size() == 23 && seen.filter(QRegularExpression("^3500302\\|2\\|12\\|When Magic and Rare")).size() == 1,
          "Netherrealm: every base affix of the four maps is remembered once, with its id and colour (" + QString::number(seen.size()) + ")");
    // The owner's map with their whole Void Chart (netherrealm_chart.log), then the logins of the two days before it: the map's
    // lines alone tell 57 of its 92 Star Talents (owner, 2026-12-26).
    const QDir fixtures = QFileInfo(fixture).dir();
    QFile fifth(fixtures.filePath("netherrealm_chart.log")), logins(fixtures.filePath("void_chart_logins.log"));
    check(fifth.open(QIODevice::ReadOnly) && logins.open(QIODevice::ReadOnly), "Void Chart: the whole chart's fixtures are found");
    write(fifth.readAll());
    VoidChartWindow* window = tab.page->openChart();
    const QString lineOnly = window->spent();
    check(lineOnly == "57/92 3/4" && window->findChild<QLabel*>("voidChartHint")->text().contains("log in again"),
          "Void Chart: the map's lines alone leave nodes out, and the window says why (" + lineOnly + ")");
    const QByteArray all = logins.readAll();
    write(all.left(all.size() / 2 + 11));
    const QString some = window->spent();
    write(all.mid(all.size() / 2 + 11));
    check(window->spent() == "92/92 4/4" && chart.without(tab.page->chartNodes(), 0) == tab.page->chartNodes(),
          "Void Chart: with the nodes named at each login all of it is there (" + some + ", then " + window->spent() + ")");
    // On another plan and back (owner, 2026-12-26): its map takes none of these logins, and the first one here again takes them all.
    third.seek(0);
    write(third.readAll());
    const QString other = window->spent();
    fifth.seek(0);
    write(fifth.readAll());
    check(other != "92/92 4/4" && window->spent() == "92/92 4/4", "Void Chart: back on a plan its map fills in whole at once (" + other + ", then " + window->spent() + ")");
    window->close();
    // The same from the logs of earlier runs, when the app opens after the logins.
    settings.remove("netherrealm/logins");
    settingsDir.mkpath("maplog2");
    QFile saved(settingsDir.filePath("maplog2/UE_game-backup-2026.12.26-11.34.52.log")), now(settingsDir.filePath("maplog2/UE_game.log"));
    fifth.seek(0);
    check(saved.open(QIODevice::WriteOnly) && saved.write(all) == all.size() && now.open(QIODevice::WriteOnly) && now.write(fifth.readAll()) > 0, "Void Chart: the saved log is written");
    saved.close();
    now.close();
    settings.setValue("gameLogDir", settingsDir.filePath("maplog2"));
    w.gameLogWatcher()->poll();
    for (int i = 0; i < 100 && window->spent() != "92/92 4/4"; ++i) {
        windowcheck::wait(50);
        w.gameLogWatcher()->poll();
    }
    check(window->spent() == "92/92 4/4", "Void Chart: logins in the logs the game saved are found too (" + window->spent() + ")");
    settings.remove("netherrealm/logins");
    tab.timemark->setCurrentText("TM7");
    log.close();
    settings.setValue("gameLogDir", folderBefore);
    w.gameLogWatcher()->poll();
}

} // namespace

void windowcheck::netherrealm(Run& run) {
    Tab tab{run.w.findChild<NetherrealmPage*>(), run.w.findChild<QCheckBox*>("netherrealmFollow"),
            run.w.findChild<QComboBox*>("netherrealmTimemark"), run.w.findChild<QPushButton*>("netherrealmClear")};
    auto* tabs = run.w.findChild<QTabWidget*>("resultTabs");
    run.check(tab.page && tab.follow && tab.timemark && tab.clear && tabs, "the Netherrealm tab exists");
    if (!tab.page || !tab.follow || !tab.timemark || !tab.clear || !tabs) return;
    QWidget* was = tabs->currentWidget();
    tabs->setCurrentWidget(tab.page);
    QApplication::processEvents();
    byHand(tab, run.check, run.lines);
    chartByHand(tab, run.check, run.lines);
    following(run.w, tab, run.check, run.lines);
    tab.page->setChart({});
    tab.clear->click();
    tabs->setCurrentWidget(was);
}
