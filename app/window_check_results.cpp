// The window check's results area: the numbers Calcs shows, the Sheet's search box and Main's list of affixes left out.
#include "window_check.h"

#include "AreaPage.h"
#include "DefenceGlance.h"
#include "Editors.h"
#include "MainWindow.h"
#include "Theme.h"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTreeWidget>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

// Opens a results tab; the Sheet and Calcs are filled as they are opened.
static void openResults(MainWindow& w, const QString& title) {
    if (auto* tabs = w.findChild<QTabWidget*>("resultTabs"))
        for (int i = 0; i < tabs->count(); ++i)
            if (tabs->tabText(i) == title) tabs->setCurrentIndex(i);
}

// A results tab that was hidden during an edit shows the build as it is once opened, and Main follows an edit made while
// another tab is open.
static void checkHiddenTabs(windowcheck::Run& run) {
    MainWindow& w = run.w;
    auto settle = [&w] {
        while (w.recalculationWaits()) QApplication::processEvents(QEventLoop::AllEvents, 20);
    };
    auto tree = [&w](const QString& hint) {
        QLineEdit* search = windowcheck::searchBox(w, hint);
        return search ? search->parentWidget()->findChild<QTreeWidget*>() : nullptr;
    };
    QTreeWidget *sheet = tree("Search stats"), *calcs = tree("Search the calculation");
    if (!sheet || !calcs) return run.check(false, "the Sheet and Calcs exist");
    auto text = [](QTreeWidget* t) {
        QStringList out;
        for (QTreeWidgetItemIterator it(t); *it; ++it) out << (*it)->toolTip(0);
        return out.join('\n');
    };
    auto main = [&w] {
        QStringList out;
        for (const QFrame* row : w.findChildren<QFrame*>("statRow"))
            if (row->isVisibleTo(&w))
                for (const QLabel* l : row->findChildren<QLabel*>()) out << l->text();
        return out;
    };
    openResults(w, "Sheet");
    openResults(w, "Calcs");
    openResults(w, "Main");
    const QString sheetBefore = text(sheet), calcsBefore = text(calcs);
    const QStringList mainBefore = main();
    run.box->setPlainText(QString(windowcheck::kEdit) + "\n+300% additional Spell Damage");
    settle();
    const bool waits = text(sheet) == sheetBefore && text(calcs) == calcsBefore;
    const QStringList mainEdited = main();
    openResults(w, "Sheet");
    const QString sheetEdited = text(sheet);
    openResults(w, "Calcs");
    run.check(waits && sheetEdited != sheetBefore && text(calcs) != calcsBefore && mainEdited != mainBefore,
              "an edit is on Main at once, and on the Sheet and Calcs when they are opened");
    run.box->setPlainText(windowcheck::kEdit);   // with Calcs open
    settle();
    const bool calcsBack = text(calcs) == calcsBefore;
    openResults(w, "Sheet");
    const bool sheetBack = text(sheet) == sheetBefore;
    openResults(w, "Main");
    run.check(calcsBack && sheetBack && main() == mainBefore, "taking the edit back restores each of them, the open one too");
}

static void checkCalcsNumbers(MainWindow& w, const std::function<void(bool, const QString&)>& check) {
    // Calcs shows big numbers as the DPS panel does ("DPS 3.868T"), not as "3.868e+12" (alpha feedback).
    static const QRegularExpression kExponent(R"(\d(?:\.\d+)?e\+?\d)");
    static const QRegularExpression kShortDps(R"(^DPS \d+\.\d+T$)");
    openResults(w, "Calcs");
    bool exponent = false, shortDps = false;
    for (QTreeWidget* tree : w.findChildren<QTreeWidget*>())
        for (QTreeWidgetItemIterator it(tree); *it; ++it)
            for (int c = 0; c < (*it)->columnCount(); ++c) {
                exponent = exponent || kExponent.match((*it)->text(c)).hasMatch();
                shortDps = shortDps || kShortDps.match((*it)->text(c)).hasMatch();
            }
    check(!exponent && shortDps, "Calcs shows big numbers as 3.868T, not 3.868e+12");
}

// Calcs' long lines go on the next row instead of being cut off (a player's request, 2026-12-30), at any width.
static void checkLongLinesWrap(MainWindow& w, const std::function<void(bool, const QString&)>& check) {
    openResults(w, "Calcs");
    auto* calcs = w.findChild<QTreeWidget*>("calcsTree");
    if (!calcs) return check(false, "Calcs exists");
    calcs->expandAll();
    const QSize was = calcs->size();
    // The rows' total height, and how many are too low for their text.
    auto measure = [&](int width) {
        calcs->resize(width, was.height());
        QApplication::processEvents();
        int total = 0, cut = 0;
        for (QTreeWidgetItemIterator it(calcs); *it; ++it) {
            if (!(*it)->parent()) continue;
            const QRect row = calcs->visualItemRect(*it);
            const int value = calcs->fontMetrics().horizontalAdvance((*it)->data(0, Qt::UserRole).toString());
            const int lines = (calcs->fontMetrics().horizontalAdvance((*it)->text(0)) + value) / std::max(1, row.width()) + 1;
            total += row.height();
            cut += row.height() < lines * calcs->fontMetrics().height();
        }
        return std::pair{total, cut};
    };
    const auto narrow = measure(320), wide = measure(2400), again = measure(320);
    if (const QString dir = qEnvironmentVariable("TOB_CALCS_SHOTS"); !dir.isEmpty()) {
        for (const int width : {320, 480}) {
            measure(width);
            calcs->grab().save(QDir(dir).filePath(QString("calcs_%1.png").arg(width)));
        }
    }
    calcs->resize(was);
    QApplication::processEvents();
    check(narrow.first > wide.first && narrow == again && narrow.second == 0 && wide.second == 0,
          QString("Calcs' long lines go on the next row (%1 px high at 320 wide, %2 at 2400; %3 cut)").arg(narrow.first).arg(wide.first).arg(narrow.second));
}

static void checkSearches(MainWindow& w, const std::function<void(bool, const QString&)>& check) {
    // Search: the Sheet keeps matching rows and the rows above them.
    openResults(w, "Sheet");
    QLineEdit* sheetSearch = windowcheck::searchBox(w, "Search stats");
    QTreeWidget* sheet = sheetSearch ? sheetSearch->parentWidget()->findChild<QTreeWidget*>() : nullptr;
    check(sheet != nullptr, "the Sheet has a search box");
    if (sheet) {
        auto visibleLeaves = [sheet] {
            int shown = 0, hidden = 0;
            std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* item) {
                (item->isHidden() ? hidden : shown) += item->childCount() == 0 ? 1 : 0;
                for (int i = 0; i < item->childCount(); ++i) walk(item->child(i));
            };
            for (int g = 0; g < sheet->topLevelItemCount(); ++g) walk(sheet->topLevelItem(g));
            return std::pair{shown, hidden};
        };
        const auto [allShown, allHidden] = visibleLeaves();
        sheetSearch->setText("cast speed");
        const auto [shown, hidden] = visibleLeaves();
        bool matchOpen = false;
        for (QTreeWidgetItem* item : sheet->findItems("Cast Speed", Qt::MatchContains | Qt::MatchRecursive))
            if (!item->isHidden()) matchOpen = matchOpen || (item->parent() && item->parent()->isExpanded());
        check(allHidden == 0 && shown > 0 && hidden > 0 && matchOpen,
              QString("Sheet search keeps %1 of %2 rows, opened to the match").arg(shown).arg(allShown));
        sheetSearch->clear();
        check(visibleLeaves().second == 0, "clearing the Sheet search shows every row again");
    }
    openResults(w, "Main");
}

// Main's note of affixes left out: there only when some are, and its link lists them with their source and reason.
// The Sheet's Damage and Defense tabs (owner, 2026-12-29): each shows its own groups, a search looks in both.
static void checkSheetTabs(MainWindow& w, const std::function<void(bool, const QString&)>& check) {
    openResults(w, "Sheet");
    auto* tabs = w.findChild<QTabBar*>("sheetParts");
    auto* sheet = w.findChild<QTreeWidget*>("sheetTree");
    QLineEdit* search = windowcheck::searchBox(w, "Search stats");
    check(tabs && sheet && search && tabs->count() == 3, "the Sheet has a Damage, a Defense and an Area tab");
    if (!tabs || !sheet || !search) return;
    auto groups = [sheet] {
        QStringList shown;
        for (int g = 0; g < sheet->topLevelItemCount(); ++g)
            if (!sheet->topLevelItem(g)->isHidden()) shown << sheet->topLevelItem(g)->text(0);
        return shown;
    };
    const QStringList damage = groups();
    tabs->setCurrentIndex(1);
    const QStringList defense = groups();
    check(damage.contains("Overall") && damage.contains("Damage") && !damage.contains("Defense") && !damage.contains("Barrier"), "Damage leaves the defences out");
    check(defense.contains("Defense") && defense.contains("Barrier") && !defense.contains("Damage") && damage.size() + defense.size() == sheet->topLevelItemCount(),
          "Defense has them, and every group is on one of the two: " + defense.join(", "));
    search->setText("cast speed");
    const bool both = groups().contains("Damage");
    search->clear();
    check(both && groups() == defense, "a search on Defense finds Damage's rows too, and clearing it brings Defense back");
    tabs->setCurrentIndex(0);
    check(groups() == damage, "and back to Damage");
}

// The Sheet's Area tab (owner, 2026-12-29): the skills whose radius is known drawn, the others named, following the build.
// TOB_AREA_SHOTS=<folder> saves it in every theme, wide and narrow.
void checkAreaTab(MainWindow& w, const std::function<void(bool, const QString&)>& check) {
    openResults(w, "Sheet");
    auto* tabs = w.findChild<QTabBar*>("sheetParts");
    auto* page = w.findChild<AreaPage*>("areaPage");
    auto* picker = w.findChild<QComboBox*>("sheetSkill");
    if (!tabs || !page || !picker) return check(false, "the Sheet has an Area tab");
    auto* diagram = page->findChild<QWidget*>("areaDiagram");
    auto text = [page](const char* name) {
        QStringList out;
        for (const QLabel* l : page->findChildren<QLabel*>(name))
            if (l->isVisibleTo(page)) out << l->text();
        return out.join(" | ");
    };
    auto show = [&w](const nlohmann::json& build) {
        w.applyBuild(build);
        windowcheck::wait(50);
        while (w.recalculationWaits()) QApplication::processEvents(QEventLoop::AllEvents, 20);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QApplication::processEvents();
    };
    tabs->setCurrentIndex(2);
    const nlohmann::json before = w.build_;
    check(!diagram->isVisibleTo(page) && !text("areaMessage").isEmpty() && text("areaUnknown").contains("True Flame Immolation") && text("areaRadius").isEmpty(),
          "one skill with no known radius: nothing drawn, and it is named: " + text("areaUnknown"));
    // Four skills: a known radius, a reach alone, two areas, and none known.
    nlohmann::json several = before;
    for (const char* gear : {"items", "equipped", "inventory"}) several.erase(gear);   // a weapon that puts its own skill in slot 1
    several["skills"]["main"] = "Hound's Fangs";
    several["skills"]["active"] = {{{"name", "Hound's Fangs"}, {"level", 20}}, {{"name", "Thunder Spike"}, {"level", 20}, {"full_dps", true}},
                                   {{"name", "Charged Pummel"}, {"level", 20}, {"full_dps", true}}, {{"name", "Savage Charge"}, {"level", 20}, {"full_dps", true}}};
    several["extra_lines"] = {"+1 Shadow Quantity", "+50% additional Skill Area"};
    show(several);
    check(diagram->isVisibleTo(page) && !page->findChild<QLabel*>("areaMessage")->isVisibleTo(page) && page->findChildren<QFrame*>("areaRow").size() == 4 && text("areaName").contains("Charged Pummel: Electric Field") &&
              text("areaName").contains("Hound's Fangs: Massive Fang") && text("areaName").contains("Thunder Spike: Shadow Tracking Area"),
          "four Full DPS skills: the known ones are drawn: " + text("areaName") + " (" + text("areaRadius") + ")");
    check(!text("areaUnknown").contains("Thunder Spike") && text("areaUnknown").contains("Savage Charge") && !text("areaUnknown").contains("Pummel") && !text("areaUnknown").contains("Hound"),
          "and the one whose radius is not known is named, not Thunder Spike, which has only its Shadows' reach: " + text("areaUnknown"));
    check(!picker->isVisibleTo(&w) && (tabs->setCurrentIndex(0), picker->isVisibleTo(&w)), "the skill list hides on Area, which shows them all");
    tabs->setCurrentIndex(2);
    // Every size at which the scroll bar comes or goes: the diagram once followed its own width and never settled.
    AreaPage alone;
    alone.setMap({{{"Burst", {"Burst", 3.0, 4.5, tob::AreaCircle::Kind::Damage, true}}}, {"Thunder Spike"}, {}}, true);
    alone.show();
    bool square = true;
    for (int width = 220; width <= 520; width += 60)
        for (int height = width + 20; height <= width + 220; height += 3) {
            alone.resize(width, height);
            QApplication::processEvents();
            const auto s = alone.findChild<AreaDiagram*>("areaDiagram")->scale();
            square = square && std::abs(s.square.width() - s.square.height()) < 0.5 && s.square.width() > 150.0;
        }
    alone.hide();
    check(square, "the diagram stays square and settles at every size of the panel");
    if (const QString dir = qEnvironmentVariable("TOB_AREA_SHOTS"); !dir.isEmpty()) {
        auto* splitter = qobject_cast<QSplitter*>(w.centralWidget());
        const QList<int> sizes = splitter->sizes();
        const QString was = theme::current().id;
        for (const theme::Tokens& t : theme::all()) {
            if (auto* b = windowcheck::setting(w, "theme_" + t.id)) b->click();
            for (const int width : {420, 300}) {
                splitter->setSizes({width, 1280 - width});
                windowcheck::wait(30);
                w.findChild<QTabWidget*>("resultTabs")->grab().save(QDir(dir).filePath(QString("area_%1_%2.png").arg(t.id).arg(width)));
            }
        }
        if (auto* b = windowcheck::setting(w, "theme_" + was)) b->click();
        splitter->setSizes(sizes);
    }
    // A fan points at the dummy, which stands where the Config tab has it; you are the middle (owner, 2027-01-01).
    nlohmann::json fan = several;
    fan["skills"]["main"] = "Thunder Slash";
    fan["skills"]["active"] = {{{"name", "Thunder Slash"}, {"level", 20}}, {{"name", "Groundshaker"}, {"level", 20}, {"full_dps", true}}};
    fan["skills"]["active"][0]["full_dps"] = true;
    fan["extra_lines"] = nlohmann::json::array();
    fan["config"]["vars"]["metres from the dummy"] = 5.0;
    show(fan);
    const auto* drawing = page->findChild<AreaDiagram*>("areaDiagram");
    const auto sc = drawing->scale();
    const tob::AreaCircle slash{.name = "Sweep Slash", .base = 5.5, .radius = 5.5, .fan = 90.0};
    auto covers = [&](double right, double up) { return drawing->outline(slash).contains(sc.square.center() + QPointF(right, -up) * sc.pixelsPerMetre()); };
    check(text("areaName").contains("Thunder Slash: Sweep Slash") && text("areaUnknown").isEmpty() && covers(5.0, 0.0) &&
              covers(3.0, 2.5) && !covers(-2.0, 0.0) && !covers(1.0, 3.0) && sc.range >= 9.0,
          "a fan in front of you, towards the dummy: " + text("areaName") + "; " + text("areaUnknown"));
    const auto parts = page->findChildren<AreaDiagram*>("areaPartDiagram");   // Thunder Slash's two, Groundshaker's two
    bool oneScale = parts.size() == 4;
    for (const QString& skill : {QString("Thunder Slash"), QString("Groundshaker")}) {
        std::vector<double> ranges;
        for (const AreaDiagram* d : parts)
            if (d->parentWidget()->findChild<QLabel*>("areaPartName")->text().startsWith(skill)) ranges.push_back(d->scale().range);
        oneScale = oneScale && ranges.size() == 2 && ranges[0] == ranges[1];
    }
    check(oneScale && text("areaPartSize").contains("reach, 90") && text("areaPartSize").contains("long, 5.5 m wide"),
          "each part of a skill has its own map, at the skill's one scale: " + text("areaPartName") + " (" + text("areaPartSize") + ")");
    if (const QString dir = qEnvironmentVariable("TOB_AREA_SHOTS"); !dir.isEmpty())
        page->findChild<QWidget*>("areaBody")->grab().save(QDir(dir).filePath("area_fan.png"));
    // Skills that land several times at once: each where it lands, green or red, with a legend (owner, 2027-01-01).
    nlohmann::json shotgun = fan;
    shotgun["skills"]["main"] = "Flame Slash";
    shotgun["skills"]["active"] = {{{"name", "Flame Slash"}, {"level", 20}, {"full_dps", true}}, {{"name", "Hammer of Ash"}, {"level", 20}, {"full_dps", true}}};
    for (const double away : {5.0, 1.4}) {
        shotgun["config"]["vars"]["metres from the dummy"] = away;
        show(shotgun);
        const QString hits = text("areaHits");
        check(away > 2.0 ? hits.contains("1 hit the dummy") && hits.contains("2 miss") && hits.contains("3 hit the dummy")
                         : hits.contains("3 hit the dummy") && hits.contains("2 miss") && hits.contains("1 hit the dummy"),
              QString("how many flames and explosions hit at %1 m: ").arg(away) + text("areaPartName") + " (" + hits + ")");
        if (const QString dir = qEnvironmentVariable("TOB_AREA_SHOTS"); !dir.isEmpty())
            page->findChild<QWidget*>("areaBody")->grab().save(QDir(dir).filePath(QString("area_hits_%1.png").arg(away)));
    }
    // Frost Impact: waves that walk forward, each wider than the last (owner, 2027-01-02).
    shotgun["skills"]["main"] = "Frost Impact";
    shotgun["skills"]["active"] = {{{"name", "Frost Impact"}, {"level", 20}, {"full_dps", true}}};
    shotgun["config"]["vars"]["metres from the dummy"] = 4.0;
    show(shotgun);
    check(text("areaHits").contains("3 hit the dummy") && text("areaHits").contains("1 miss") && text("areaPartName").contains("First wave"),
          "Frost Impact's waves: " + text("areaPartName") + " (" + text("areaHits") + ")");
    if (const QString dir = qEnvironmentVariable("TOB_AREA_SHOTS"); !dir.isEmpty())
        page->findChild<QWidget*>("areaBody")->grab().save(QDir(dir).filePath("area_frost_impact.png"));
    nlohmann::json none = several;
    none["skills"]["main"] = "Homing Frost Bolt";
    none["skills"]["active"] = {{{"name", "Homing Frost Bolt"}, {"level", 20}}};
    show(none);
    check(!diagram->isVisibleTo(page) && text("areaMessage").startsWith("None of") && text("areaUnknown").isEmpty(), "a skill without an area: " + text("areaMessage"));
    none["skills"]["main"] = "";
    none["skills"]["active"] = nlohmann::json::array();
    show(none);
    check(!diagram->isVisibleTo(page) && text("areaMessage").startsWith("Choose a main skill"), "no main skill: " + text("areaMessage"));
    show(before);
    check(text("areaUnknown").contains("True Flame Immolation"), "and the build is back");
    tabs->setCurrentIndex(0);
}

static void checkEnergyShort(windowcheck::Run& run) {
    MainWindow& w = run.w;
    auto settle = [&w] {
        windowcheck::wait(50);
        while (w.recalculationWaits()) QApplication::processEvents(QEventLoop::AllEvents, 20);
    };
    auto warned = [&w] {   // the note, and the row's "-10 left"
        bool note = false, row = false;
        for (const QLabel* l : w.findChildren<QLabel*>()) {
            if (!l->isVisibleTo(&w)) continue;
            note = note || l->text().contains("need more Energy than the character has");
            row = row || QString(l->text()).remove(QRegularExpression("<[^>]*>")).contains(QRegularExpression("^-\\d+(\\.\\d+)?(e\\+\\d+)? left \\("));
        }
        return note && row;
    };
    openResults(w, "Main");
    const QString before = run.box->toPlainText();
    const bool first = warned();
    run.box->setPlainText(before + "\n-5000 Max Energy");
    settle();
    run.check(!first && warned(), "supports over the character's Energy are warned about, with how much is missing");
    run.box->setPlainText(before);
    settle();
}

static void checkUnsupported(windowcheck::Run& run) {
    MainWindow& w = run.w;
    auto settle = [&w] {
        windowcheck::wait(50);
        while (w.recalculationWaits()) QApplication::processEvents(QEventLoop::AllEvents, 20);
    };
    auto note = [&w]() -> QLabel* {
        for (QLabel* l : w.findChildren<QLabel*>())
            if (l->isVisibleTo(&w) && l->text().contains("href='unsupported'")) return l;
        return nullptr;
    };
    openResults(w, "Main");
    run.check(!note(), "no note of affixes left out while every affix is read");
    const QString before = run.box->toPlainText(), line = "+5% Unreadable Line";
    run.box->setPlainText(before + "\n" + line);
    settle();
    QLabel* label = note();
    run.check(label && label->text().contains("1 affix is"), "an affix that is not read gives Main its note");
    if (label) {
        emit label->linkActivated("unsupported");
        auto* dialog = w.findChild<QDialog*>("unsupportedAffixes");
        auto* table = dialog ? dialog->findChild<QTableWidget*>() : nullptr;
        run.check(table && table->rowCount() == 1 && table->item(0, 0)->text() == line && !table->item(0, 1)->text().isEmpty() &&
                      !table->item(0, 2)->text().isEmpty(),
                  "its link lists the affix with its source and reason");
        if (const QString dir = qEnvironmentVariable("TOB_RESULTS_SHOTS"); dialog && !dir.isEmpty()) {
            w.grab().save(QDir(dir).filePath("note.png"));
            dialog->grab().save(QDir(dir).filePath("unsupported.png"));
        }
        if (dialog) dialog->close();
    }
    run.box->setPlainText(before);
    settle();
    run.check(!note(), "the note goes once the affix does");
}

// The Max hit (crit) button: off at the start, and it turns the Max hit column to crits and back.
static void checkMaxHitButton(MainWindow& w, const std::function<void(bool, const QString&)>& check) {
    auto* button = w.findChild<QPushButton*>("maxHitCrit");
    check(button && !button->isChecked(), "Max hit shows a normal hit by default");
    if (!button) return;
    auto grid = [&w] {   // every text on show
        QStringList texts;
        for (QLabel* l : w.findChildren<QLabel*>())
            if (l->isVisibleTo(&w)) texts << l->text();
        return texts;
    };
    const QStringList normal = grid();
    button->click();
    const QStringList crit = grid();
    const QString one = ">Max hit<", other = ">Max hit (crit)<";   // the column's header
    check(normal.join('\n').contains(one) && !crit.join('\n').contains(one) && crit.join('\n').contains(other),
          "the button turns Max hit to hits that crit");
    button->click();
    check(grid() == normal, "and back to normal hits");
    // Her Module's Minions are immune to damage (Modularization: Sever).
    const QString all = normal.join('\n');
    check(all.contains("Your Minions: the biggest hit each survives") && all.contains("Ratlin Stormer Captain<") && all.contains(">Immune<"),
          "your Minions' Life and max hits show under yours");
    check(all.contains("They take 4.3 % of each hit on you, and live through that part"), "and that they live through what they take for you");
}

// The hero trait's figures: the same rows on Main and in the Sheet (the check's build is a Sage: her Elixirs' uptimes).
static void checkTraitStats(MainWindow& w, const std::function<void(bool, const QString&)>& check) {
    openResults(w, "Sheet");
    QLineEdit* search = windowcheck::searchBox(w, "Search stats");
    QTreeWidget* sheet = search ? search->parentWidget()->findChild<QTreeWidget*>() : nullptr;
    QStringList sheetRows;
    if (sheet)
        for (int g = 0; g < sheet->topLevelItemCount(); ++g)
            if (QTreeWidgetItem* group = sheet->topLevelItem(g); group->text(0).startsWith("Hero Trait Effects"))
                for (int i = 0; i < group->childCount(); ++i) sheetRows << group->child(i)->text(0);
    openResults(w, "Main");
    QStringList names;
    bool heading = false;
    for (const QLabel* l : w.findChildren<QLabel*>()) heading = heading || (l->isVisibleTo(&w) && l->text().contains("Hero Trait Effects"));
    for (const QFrame* row : w.findChildren<QFrame*>("statRow"))
        if (row->isVisibleTo(&w))
            for (const QLabel* l : row->findChildren<QLabel*>()) names << QString(l->text()).remove(QRegularExpression("<[^>]*>"));
    bool all = !sheetRows.isEmpty();
    for (const QString& r : sheetRows)
        all = all && std::any_of(names.begin(), names.end(), [&](const QString& n) { return !n.isEmpty() && r.startsWith(n); });
    check(heading && all, QString("the hero trait's %1 figures are on Main and in the Sheet").arg(sheetRows.size()));
}

// Main gives the DPS and the Defences half its height each: more Full DPS skills make the DPS list scroll, and take
// nothing from the Defences (owner, 2026-12-24: five skills left them two rows).
static void checkMainHalves(MainWindow& w, const std::function<void(bool, const QString&)>& check) {
    openResults(w, "Main");
    auto* list = w.findChild<QScrollArea*>("dpsList");
    auto* button = w.findChild<QPushButton*>("maxHitCrit");
    auto* parts = list ? list->widget()->findChild<QFrame*>("statRows") : nullptr;   // the first in the list
    if (!list || !button || !parts) return check(false, "Main has its DPS list and Defences");
    QWidget* defences = button->parentWidget();
    const int before = defences->height();
    const bool shown = !parts->isHidden();
    std::vector<QFrame*> extra;
    for (int i = 0; i < 12; ++i) {   // as twelve more skills would be
        extra.push_back(new QFrame);
        extra.back()->setFixedHeight(28);
        parts->layout()->addWidget(extra.back());
    }
    parts->show();
    windowcheck::wait(50);
    const int after = defences->height();
    if (const QString dir = qEnvironmentVariable("TOB_RESULTS_SHOTS"); !dir.isEmpty()) w.grab().save(QDir(dir).filePath("main.png"));
    const int half = defences->parentWidget()->height() / 2;
    check(before == after && after >= half - 20 && list->verticalScrollBar()->maximum() > 0,
          QString("twelve more Full DPS skills leave the Defences their half (%1 px, then %2, of %3)").arg(before).arg(after).arg(2 * half));
    for (QFrame* f : extra) delete f;
    parts->setVisible(shown);
    windowcheck::wait(50);
}

// Temporary Life and Mana: a bright layer over the bottom of each hexagon and a line of text, as in the game.
// TOB_RESULTS_SHOTS=<folder> saves it.
static void checkTemporaryLayer(const std::function<void(bool, const QString&)>& check) {
    tob::Defences d;
    d.maxLife = d.unsealedLife = 4279.0;
    d.maxEnergyShield = 740.0;
    d.maxMana = 1024.0;
    d.sealedMana = 718.0;
    d.sealedManaPercent = 70.1;
    d.unsealedMana = 306.0;
    DefenceGlance glance;
    glance.setDefences(d);
    const int plainHeight = glance.sizeHint().height();
    const QStringList plain = glance.texts();
    d.temporaryLife = 855.0;   // counted in the engine's max, not in the one shown
    d.maxLife += 855.0;
    d.unsealedLife += 855.0;
    d.temporaryMana = 204.0;
    d.maxMana += 204.0;
    d.unsealedMana += 204.0;
    glance.setDefences(d);
    glance.resize(420, glance.sizeHint().height());
    const QImage image = glance.grab().toImage();
    QStringList with = glance.texts();
    const bool own = with.size() == plain.size() + 2;
    for (const QString& row : plain) with.removeOne(row);
    check(own && with.size() == 2 && with[0].contains("855") && with[1].contains("204"), "the max shown leaves the Temporary part to its own line");
    // Just under each hexagon's tip, where only the layer reaches (it is 140 px high from 2 px down).
    int life = 0, mana = 0;
    for (int x = 0; x < image.width(); ++x)
        for (int y = 143; y <= 145; ++y) {
            const QColor c = image.pixelColor(x, y);
            life += c.red() > c.green() + 60 && c.red() > c.blue() + 60;
            mana += c.blue() > c.red() + 60;
        }
    if (const QString dir = qEnvironmentVariable("TOB_RESULTS_SHOTS"); !dir.isEmpty()) image.save(QDir(dir).filePath("temporary.png"));
    check(life > 0 && mana > 0, QString("Temporary Life and Mana lie over their hexagons (%1 and %2 px past the rim)").arg(life).arg(mana));
    d.sealedLife = 500.0;
    glance.setDefences(d);
    check(glance.sizeHint().height() > plainHeight, "a fourth line of Life text gets its room");
}

void windowcheck::results(Run& run) {
    checkTemporaryLayer(run.check);
    checkMainHalves(run.w, run.check);
    checkTraitStats(run.w, run.check);
    checkMaxHitButton(run.w, run.check);
    checkCalcsNumbers(run.w, run.check);
    checkLongLinesWrap(run.w, run.check);
    checkSearches(run.w, run.check);
    checkSheetTabs(run.w, run.check);
    checkAreaTab(run.w, run.check);
    checkUnsupported(run);
    checkEnergyShort(run);
    checkHiddenTabs(run);
}
