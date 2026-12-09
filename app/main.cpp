#include "Editors.h"
#include "NewItemWizard.h"
#include "DummyPage.h"
#include "MainWindow.h"
#include "ConfigPage.h"
#include "PositionBox.h"
#include "LoadoutBar.h"
#include "FeedbackCheck.h"
#include "LinkHandler.h"
#include "CheckColour.h"
#include "Theme.h"
#include "NotesPage.h"
#include "ShareCode.h"
#include "SummaryPage.h"
#include "Editors.h"
#include "GameItemsDialog.h"
#include "FollowerEditor.h"
#include "GameLogWatcher.h"
#include "HeroEditor.h"
#include "SlateEditor.h"

#include <QApplication>
#include <QIcon>
#include <QDir>
#include <QSettings>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QShortcut>
#include <QTreeWidget>
#include <QToolButton>
#include <QMenu>
#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QElapsedTimer>
#include <QEnterEvent>
#include <QEventLoop>
#include <QFile>
#include <QFrame>
#include <QFileInfo>
#include <QCheckBox>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QAbstractSpinBox>
#include <QSpinBox>
#include <QKeyEvent>
#include <QKeySequence>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QTableWidget>
#include <QTextEdit>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <memory>

// Qt's own entry for a key press's shortcut handling (QtGui exports it for QTest); the window test sends Ctrl+Z with it.
Q_GUI_EXPORT bool qt_sendShortcutOverrideEvent(QObject* o, ulong timestamp, int k, Qt::KeyboardModifiers mods,
                                               const QString& text = QString(), bool autorep = false, ushort count = 1);

// UI test: Undo and Redo keep each tab's selection (alpha feedback, 2026-11-01: the Skills tab went back to the first
// skill).
static void checkSelectionKept(QWidget& w, QAction* undo, QAction* redo, const std::function<void(bool, const QString&)>& check) {
    if (auto* skills = w.findChild<SkillsEditor*>()) {
        skills->selectSkillForTest("active", 2);
        undo->trigger();
        QApplication::processEvents();
        const auto afterUndo = skills->selectedSkillForTest();
        redo->trigger();
        QApplication::processEvents();
        const auto afterRedo = skills->selectedSkillForTest();
        check(afterUndo == std::pair<std::string, int>{"active", 2} && afterRedo == afterUndo,
              "Undo and Redo keep the Skills tab's selected skill");
    } else {
        check(false, "Undo and Redo keep the Skills tab's selected skill (no Skills tab found)");
    }
}

// UI test (issue #3, 2026-12-03: a crash "changing mobility skills used recently in config"): with Show all
// configurations, the Mobility rows are switched and typed into, the pointer on them, while each change's recalculation
// and the Config passes come back. The window must live through it and exit cleanly: the passes still running when it
// closed read the game data after MainWindow had freed it (now ~MainWindow deletes the pages first).
static void checkConfigMobility(QWidget& w, const std::function<void(bool, const QString&)>& check, QStringList& lines) {
    auto* page = w.findChild<ConfigPage*>();
    if (!page) return check(false, "the Config tab exists");
    for (QTabWidget* tabs : w.findChildren<QTabWidget*>())
        if (const int at = tabs->indexOf(page); at >= 0) tabs->setCurrentIndex(at);
    auto wait = [](int ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    if (auto* showAll = page->findChild<QPushButton*>("showAll")) showAll->setChecked(true);
    wait(300);
    auto row = [page](const std::string& name) -> ConfigRow* {
        for (ConfigRow* r : page->findChildren<ConfigRow*>())
            if (r->name() == name && !r->isHidden()) return r;
        return nullptr;
    };
    auto hover = [](QWidget* r) {
        QEnterEvent enter(QPointF(5, 5), QPointF(5, 5), QPointF(5, 5));
        QApplication::sendEvent(r, &enter);
    };
    int steps = 0;
    for (int round = 0; round < 4; ++round)
        for (const char* pick : {"On", "Off"}) {
            ConfigRow* used = row("used mobility skill recently");
            if (!used) break;
            hover(used);
            for (QPushButton* b : used->findChildren<QPushButton*>())
                if (b->text() == pick) b->click();
            ++steps;
            wait(round % 2 ? 900 : 60);   // before and after the recalculation
        }
    for (const char* text : {"3", "40", "", "1e300", "0"}) {
        ConfigRow* count = row("mobility skills cast recently");
        auto* box = count ? count->findChild<QLineEdit*>() : nullptr;
        if (!box) break;
        hover(count);
        box->setFocus();
        box->setText(text);
        emit box->editingFinished();
        ++steps;
        const QPointer<ConfigRow> kept(count);   // the recalculation may rebuild the rows
        wait(400);
        if (!kept) continue;
        for (const QPointer<QToolButton> b : kept->findChildren<QToolButton*>("step")) {
            if (!kept || !b || row("mobility skills cast recently") != kept) break;
            b->click();
            wait(30);
        }
    }
    lines << QString("     Config mobility steps: %1").arg(steps);
    check(steps >= 8, "switching and typing into the Mobility rows of the Config tab leaves the window running");
}

// UI test: the Config tab's Position box (owner, 2026-12-09): a click on the map sets the distance, its reset drops it.
// TOB_UITEST_CONFIG_SHOT=<folder> saves the box (position.png, position_set.png).
static void checkPosition(QWidget& w, const std::function<void(bool, const QString&)>& check) {
    auto* page = w.findChild<ConfigPage*>();
    PositionBox* box = page ? page->positionBox() : nullptr;
    if (!box) return check(false, "the Config tab has the Position box");
    for (QTabWidget* tabs : w.findChildren<QTabWidget*>())
        if (const int at = tabs->indexOf(page); at >= 0) tabs->setCurrentIndex(at);
    PositionMap* map = box->map();
    auto wait = [](int ms) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < ms) QApplication::processEvents(QEventLoop::AllEvents, 20);
    };
    const QString dir = qEnvironmentVariable("TOB_UITEST_CONFIG_SHOT");
    wait(100);
    if (!dir.isEmpty()) box->grab().save(QDir(dir).filePath("position.png"));
    const PlayerPosition before = map->position();
    const QPointF at = map->pointOf({7.6, 35.0});
    for (const QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent e(type, at, map->mapToGlobal(at), Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                      Qt::NoModifier);
        QApplication::sendEvent(map, &e);
    }
    wait(500);
    auto* metres = box->findChild<QLineEdit*>("configValue");
    check(metres && metres->text() == "7.6" && std::abs(map->position().metres - 7.6) < 0.01 && std::abs(map->position().angle - 35.0) < 1.5,
          "a click on the Position map sets the distance to the dummy (" + (metres ? metres->text() : QString()) + " m)");
    if (!dir.isEmpty()) box->grab().save(QDir(dir).filePath("position_set.png"));
    if (auto* reset = box->findChild<QToolButton*>("reset")) reset->click();
    wait(500);
    check(std::abs(map->position().metres - before.metres) < 0.01, "the Position box's reset goes back to the assumed distance");
}

// UI test: the Config tab (owner, 2026-11-11). Only what the calculation reads shows, worked-out stats only with "Show
// all configurations"; values show what the engine uses (no "auto"); hovering a row works out what changing it does to
// the DPS and shows it on the page (no tooltip).
static void checkConfigTab(QWidget& w, const std::function<void(bool, const QString&)>& check, QStringList& lines) {
    auto* page = w.findChild<ConfigPage*>();
    if (!page) return check(false, "the Config tab exists");
    // The pass that hides the rows that change nothing (owner, 2026-11-11) runs in the background after each edit.
    QElapsedTimer settle;
    settle.start();
    while (settle.elapsed() < 20000 && page->relevanceBusy()) QApplication::processEvents(QEventLoop::AllEvents, 50);
    lines << QString("     Config pass settled in %1 ms").arg(settle.elapsed());
    check(!page->relevanceBusy(), "the Config tab finds which rows change the DPS");
    QStringList names;
    for (const std::string& n : page->shownNames()) names << QString::fromStdString(n);
    lines << "     Config: " + names.join(", ");
    check(names.contains("damage cap") && !names.contains("ring of blades hits per blade") && !names.contains("armor"),
          "Config keeps the damage cap the build sets, and lists neither another skill's values nor worked-out stats");
    check(names.contains("cursed") && !names.contains("knocked back"),
          "Config shows the rows that change the DPS (Cursed) and hides those that do not (Knocked Back)");
    auto row = [page](const std::string& name) -> ConfigRow* {
        for (ConfigRow* r : page->findChildren<ConfigRow*>())
            if (r->name() == name && !r->isHidden()) return r;
        return nullptr;
    };
    ConfigRow* cap = row("damage cap");
    auto* line = page->findChild<QLabel*>("hoverLine");
    if (cap && line) {
        QEnterEvent enter(QPointF(5, 5), QPointF(5, 5), QPointF(5, 5));
        QApplication::sendEvent(cap, &enter);
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 8000 && (!line->text().contains("DPS") || line->text().contains("…")))
            QApplication::processEvents(QEventLoop::AllEvents, 50);
        lines << "     Config hover: " + line->text();
        check(line->text().contains("Off → On") && line->text().contains("DPS"), "hovering a Config row shows its DPS change on the page");
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(cap, &leave);
    }
    // TOB_UITEST_CONFIG_SHOT=<folder>: the tab as shown (config.png) and with its "cursed" row hovered (config_hover.png).
    if (const QString dir = qEnvironmentVariable("TOB_UITEST_CONFIG_SHOT"); !dir.isEmpty() && line) {
        for (QTabWidget* tabs : w.findChildren<QTabWidget*>())
            if (const int at = tabs->indexOf(page); at >= 0) tabs->setCurrentIndex(at);
        QApplication::processEvents();
        w.grab().save(QDir(dir).filePath("config.png"));
        for (ConfigRow* hovered : page->findChildren<ConfigRow*>())
            if (hovered->name() == "cursed") {
                QEnterEvent enter(QPointF(5, 5), QPointF(5, 5), QPointF(5, 5));
                QApplication::sendEvent(hovered, &enter);
                QElapsedTimer clock;
                clock.start();
                while (clock.elapsed() < 8000 && !line->text().contains("%")) QApplication::processEvents(QEventLoop::AllEvents, 50);
                w.grab().save(QDir(dir).filePath("config_hover.png"));
                QEvent leave(QEvent::Leave);
                QApplication::sendEvent(hovered, &leave);
            }
    }
    // Parsed lines (owner, 2026-11-22): each Custom modifier line with what it reads as and the DPS it gives.
    QElapsedTimer parsing;
    parsing.start();
    while (parsing.elapsed() < 10000 && page->parsedLinesBusy()) QApplication::processEvents(QEventLoop::AllEvents, 50);
    const QStringList parsed = page->parsedLinesShown();
    for (const QString& p : parsed) lines << "     Parsed line: " + p;
    check(parsed.size() == 1 && parsed[0].startsWith("+10% Spell Damage | ") && parsed[0].endsWith("%") && parsed[0].contains("| +"),
          "the Parsed lines column shows the Custom modifier with what it reads as and the DPS it gives");
    auto* showAll = page->findChild<QPushButton*>("showAll");
    if (showAll) showAll->setChecked(true);
    const std::size_t all = page->shownNames().size();
    ConfigRow* level = row("enemy level");   // changes nothing for this build: shown with Show all
    const QLineEdit* levelBox = level ? level->findChild<QLineEdit*>() : nullptr;
    check(levelBox && levelBox->text() == "90" && !level->overridden(), "Config shows the enemy level the engine uses (90), not auto");
    if (showAll) showAll->setChecked(false);
    check(all > page->shownNames().size(), QString("Show all configurations adds the worked-out values (%1 rows)").arg(all));
    checkPosition(w, check);
}

// UI test: the Dummy tab (owner, 2026-11-09). Nothing runs until Recount. Instant runs the whole run length at once;
// Live plays the run, Stop recounting freezes it where it is, and it stops by itself at the run length. Once stopped,
// the spread over runs of that length is shown, around the long-run average. Every Recount rolls afresh.
// A fresh build's Summary keeps every section's empty slots (owner, 2026-12-06: a bare "No ..." line in each left a
// sparse page): the hero and its traits, the skill slots, the follower's three, the talent pages, the Pactspirit chains.
static void checkFreshSummary(QWidget& w, const std::function<void(bool, const QString&)>& check, QStringList& lines) {
    auto* page = w.findChild<SummaryPage*>();
    if (!page) return check(false, "the fresh build's Summary shows its empty slots (no Summary page)");
    page->refreshNow();
    QApplication::processEvents();
    std::map<QString, int> empty;
    for (QFrame* box : page->findChildren<QFrame*>()) {
        if (box->objectName() != "summarySection" && box->objectName() != "summaryConfig") continue;
        const auto* head = box->findChild<QLabel*>("summaryJump");
        if (!head) continue;
        int n = 0;
        for (QWidget* c : box->findChildren<QWidget*>("summaryPicture")) n += c->isVisibleTo(page) ? 1 : 0;
        empty[head->property("tab").toString()] = n;
    }
    QStringList seen;
    for (const auto& [tab, n] : empty) seen << QString("%1 %2").arg(tab).arg(n);
    lines << "     fresh Summary, empty slots: " + seen.join(", ");
    // Hero 1 + 8, Skills 9, Follower 4, Talents 4 + 5, Pactspirits 3 x 7, Slates the empty board.
    check(empty["Hero"] >= 9 && empty["Skills"] >= 9 && empty["Follower"] >= 4 && empty["Talents"] >= 9 && empty["Pactspirits"] >= 21 &&
              empty["Slates"] >= 1,
          "a fresh build's Summary keeps every section's empty slots");
    if (const QString dir = qEnvironmentVariable("TOB_SUMMARY_SHOT"); !dir.isEmpty())
        if (QWidget* content = page->findChild<QWidget*>("summaryContent")) content->grab().save(QDir(dir).filePath("summary_fresh.png"));
}

static int checkThemeSwitches(QWidget& w, const QString& report);   // below, with the theme checks

// TOB_UITEST with TOB_UITEST_FRESH: the window opens as the app does with no build named, on a fresh, clean new build
// (owner, 2026-11-10), with nothing added to Recent. Writes the report and quits.
static int checkFreshStart(QWidget& w, const QString& report) {
    if (qEnvironmentVariableIsSet("TOB_UITEST_THEMES")) return checkThemeSwitches(w, report);   // its own run, on Mia_Sage_2
    // TOB_UITEST_CONFIG_EXIT (with a build named, issue #3): the Config steps on that build, then the window closes at
    // once, its passes still running; the process must exit cleanly (exit code 0). A Mobility build with long passes
    // (Bmlego_gale2) crashed every time before ~MainWindow deleted the pages first.
    if (qEnvironmentVariableIsSet("TOB_UITEST_CONFIG_EXIT")) {
        QTimer::singleShot(1500, &w, [&w, report] {
            QStringList lines;
            auto check = [&lines](bool ok, const QString& what) { lines << QString(ok ? "ok   " : "FAIL ") + what; };
            checkConfigMobility(w, check, lines);
            QFile out(report);
            if (out.open(QIODevice::WriteOnly | QIODevice::Text)) out.write(lines.join('\n').toUtf8() + '\n');
            QApplication::exit(0);
        });
        return QApplication::exec();
    }
    QTimer::singleShot(1500, &w, [&w, report] {
        QStringList lines;
        auto check = [&lines](bool ok, const QString& what) { lines << QString(ok ? "ok   " : "FAIL ") + what; };
        QAction* undo = nullptr;
        for (QAction* a : w.findChildren<QAction*>())
            if (a->text() == "Undo") undo = a;
        // A package with a start build (data/start_build.txt) opens on it instead, as clean.
        const QString shipped = w.property("startBuild").toString();
        const QString start = shipped.isEmpty() ? QString("Untitled build") : shipped;
        lines << "     start: " + w.windowTitle();
        check(w.windowTitle().startsWith(start + " - ") && undo && !undo->isEnabled(),
              shipped.isEmpty() ? "the app starts on a fresh new build, clean, with nothing to undo"
                                : "the app starts on the package's start build (" + shipped + "), clean, with nothing to undo");
        const QStringList recent = QSettings().value("recentBuilds").toStringList();
        check(shipped.isEmpty() ? recent.isEmpty() : recent.size() == 1 && QFileInfo(recent[0]).fileName() == shipped,
              shipped.isEmpty() ? "starting adds nothing to Recent" : "starting adds only the start build to Recent");
        if (shipped.isEmpty()) checkFreshSummary(w, check, lines);
        // A fresh install opens in the Game theme, listed first under View > Theme (owner, 2026-12-06).
        const QMenu* themes = w.findChild<QMenu*>("themeMenu");
        check(theme::current().id == "game" && themes && !themes->actions().isEmpty() &&
                  themes->actions().first()->objectName() == "theme_game" && themes->actions().first()->isChecked(),
              "a fresh install opens in the Game theme, first under View > Theme");
        QFile out(report);
        if (out.open(QIODevice::WriteOnly | QIODevice::Text)) out.write(lines.join('\n').toUtf8() + '\n');
        QApplication::exit(0);
    });
    return QApplication::exec();
}

static void checkDummyTab(QWidget& w,const std::function<void(bool, const QString&)>& check, QStringList& lines) {
    auto* page = w.findChild<DummyPage*>();
    QTabWidget* tabs = nullptr;
    for (QTabWidget* t : w.findChildren<QTabWidget*>())
        if (page && t->indexOf(page) >= 0) tabs = t;
    auto* mode = page ? page->findChild<QComboBox*>("dummyMode") : nullptr;
    auto* speed = page ? page->findChild<QComboBox*>("dummySpeed") : nullptr;
    auto* seconds = page ? page->findChild<QSpinBox*>("dummySeconds") : nullptr;
    auto* recount = page ? page->findChild<QPushButton*>("dummyRecount") : nullptr;
    check(page && tabs && mode && speed && seconds && recount, "the Dummy tab and its Recount button exist");
    if (!page || !tabs || !mode || !speed || !seconds || !recount) return;
    auto wait = [](int ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    QWidget* was = tabs->currentWidget();
    tabs->setCurrentWidget(page);
    QApplication::processEvents();
    check(page->chartPoints() == 0 && page->rows().isEmpty() && page->meterText().contains("Duration: 00:00:00") &&
              recount->text() == "Recount",
          "the Dummy waits for Recount");
    // A short window (owner, 2026-11-10: a 1080p screen squeezed the meter and the table): the page scrolls, its parts keep
    // their full height. Dev: TOB_DUMMY_SHORT_SHOT=<png> saves the page then.
    {
        const QSize full = w.size();
        w.resize(1280, 760);
        QApplication::processEvents();
        auto* meter = page->findChild<QWidget*>("dummyMeterPanel");
        auto* table = page->findChild<QWidget*>("dummyTable");
        auto* scroll = page->findChild<QWidget*>("dummyScroll");
        // The meter's full height at its width: its row names wrap in a narrow panel.
        const int meterFull = !meter ? 0 : meter->hasHeightForWidth() ? meter->heightForWidth(meter->width()) : meter->sizeHint().height();
        check(meter && table && scroll && meter->height() >= meterFull && table->height() == table->minimumHeight(),
              QString("a short window scrolls the Dummy page, the meter and the table at full height (meter %1 of %2)")
                  .arg(meter ? meter->height() : 0)
                  .arg(meterFull));
        if (const QString shot = qEnvironmentVariable("TOB_DUMMY_SHORT_SHOT"); !shot.isEmpty()) page->grab().save(shot);
        w.resize(full);
        QApplication::processEvents();
    }

    mode->setCurrentText("Instant");
    recount->click();
    const tob::DummyReport& rep = page->report();
    bool filled = page->rows().size() == 3;
    for (const QString& row : page->rows()) filled = filled && !row.contains("||") && !row.endsWith('|');
    for (const QString& row : page->meterText().split(u'\n')) lines << "     Dummy (Instant): " + row;
    for (const QString& row : page->rows()) lines << "     Dummy spread: " + row;
    check(!page->running() && filled && page->chartPoints() == 60 * tob::kDummyFramesPerSecond &&
              page->meterText().contains("Duration: 00:01:00"),
          "Instant runs the whole 60 s at once");
    check(rep.averageDps > 0.0 && std::abs(rep.span.p50 / rep.averageDps - 1.0) < 0.1,
          QString("the Dummy runs read around the long-run average (median %1 of %2)").arg(rep.span.p50).arg(rep.averageDps));
    // Life, Mana and Energy Shield beside the meter; this build's Life holds steady (no Life swing), so it stays full.
    check(page->findChild<QWidget*>("dummyDefences") && page->shownLife() < 0.0 && page->shownMana() < 0.0,
          "the Dummy tab shows the Life and Mana hexagons");
    // Dev: TOB_DUMMY_SHOT=<png> saves the tab after the Instant run (its chart and table filled).
    if (const QString shot = qEnvironmentVariable("TOB_DUMMY_SHOT"); !shot.isEmpty()) page->grab().save(shot);
    // The dummy's damage cap: this build's 4T or so rarely tops 3T in a 0.2 s window, so it reads a little lower.
    if (auto* cap = page->findChild<QCheckBox*>("dummyCap")) {
        cap->setChecked(true);
        recount->click();
        const double capped = page->report().span.p50;
        check(capped > 0.0 && capped <= rep.averageDps * 1.1, QString("the Dummy damage cap runs (median %1)").arg(capped));
        cap->setChecked(false);
        recount->click();
    } else {
        check(false, "the Dummy damage cap box exists");
    }
    // The Advanced Dummy (owner, 2026-11-09): the tab stays as it was; its button opens a window with the same page plus
    // the start (Cold Start: from town, combat buffs build up, so a run reads no more than Pre-buffed) and the timeline.
    auto* more = page->findChild<QPushButton*>("dummyAdvanced");
    auto* tabStart = page->findChild<QComboBox*>("dummyStart");
    auto* tabTimeline = page->findChild<QWidget*>("dummyTimeline");
    check(more && (!tabStart || tabStart->isHidden()) && tabTimeline && tabTimeline->isHidden(),
          "the Dummy tab has no Start box or timeline, and an Advanced Dummy button");
    if (more) more->click();
    QApplication::processEvents();
    auto* advanced = w.findChild<DummyPage*>("advancedDummyPage");
    auto* start = advanced ? advanced->findChild<QComboBox*>("dummyStart") : nullptr;
    auto* advancedRecount = advanced ? advanced->findChild<QPushButton*>("dummyRecount") : nullptr;
    check(advanced && advanced->isVisible() && start && !start->isHidden() && advancedRecount &&
              advanced->findChild<QWidget*>("dummyTable")->isHidden() && advanced->findChild<QWidget*>("dummyDebuffTimeline"),
          "Advanced Dummy opens with its Start box and both timelines, without the spread table");
    if (advanced && start && advancedRecount) {
        advanced->findChild<QComboBox*>("dummyMode")->setCurrentText("Instant");
        advancedRecount->click();
        const double pre = advanced->report().span.p50;
        const int preRows = advanced->timelineRows();
        start->setCurrentText("Cold Start");
        advancedRecount->click();
        const double cold = advanced->report().span.p50;
        lines << QString("     Advanced Dummy Cold Start: median %1 against Pre-buffed %2, timeline rows %3 / %4")
                     .arg(cold).arg(pre).arg(advanced->timelineRows()).arg(preRows);
        check(pre > 0.0 && cold > 0.0 && cold <= pre * 1.03 && advanced->timelineRows() == preRows,
              "Advanced Dummy: Cold Start runs and reads no more than Pre-buffed");
        // Dev: TOB_ADVANCED_SHOT=<png> saves the Advanced Dummy after its Cold Start run.
        if (const QString shot = qEnvironmentVariable("TOB_ADVANCED_SHOT"); !shot.isEmpty()) {
            QCoreApplication::processEvents();
            advanced->grab().save(shot);
        }
        advanced->window()->close();
    }
    const QString first = page->meterText();
    recount->click();
    check(page->meterText() != first, "each Recount rolls a new run");

    mode->setCurrentText("Live");
    speed->setCurrentText("20x");
    recount->click();
    check(page->running() && recount->text() == "Stop recounting" && page->rows().isEmpty(), "Live: Recount starts a run");
    wait(400);
    const int played = page->chartPoints();
    check(page->running() && played > 1 && played < 60 * tob::kDummyFramesPerSecond, "Live: the meter moves as the run plays");
    recount->click();   // Stop recounting
    const int stoppedAt = page->chartPoints();
    const QString frozen = page->meterText();
    wait(200);
    lines << "     Dummy (Live, stopped): " + frozen.split(u'\n').join(", ");
    check(!page->running() && recount->text() == "Recount" && page->chartPoints() == stoppedAt && page->meterText() == frozen &&
              !frozen.contains("Duration: 00:00:00") && page->rows().size() == 3,
          "Live: Stop recounting freezes the run where it is and compares it");
    seconds->setValue(1);
    recount->click();
    wait(400);
    check(!page->running() && page->chartPoints() == tob::kDummyFramesPerSecond, "Live: the run stops by itself at its length");
    seconds->setValue(60);
    speed->setCurrentText("1x");
    tabs->setCurrentWidget(was);
}

// Build Loadouts (owner, 2026-11-22): the bar above the results panel; a new loadout, Ctrl+1 and Ctrl+Tab switch, each
// one Undo step; Edit Loadouts lists each one's Full DPS. Undone back to the build as opened.
static void checkLoadouts(QWidget& w, QAction* undo, const std::function<void(bool, const QString&)>& check, QStringList& lines) {
    auto* bar = w.findChild<LoadoutBar*>("loadoutBar");
    QTabWidget* results = nullptr;
    if (bar)
        for (QTabWidget* t : bar->parentWidget()->findChildren<QTabWidget*>(Qt::FindDirectChildrenOnly))
            if (t->tabText(0) == "Main") results = t;
    check(bar && results && bar->picker()->itemText(bar->picker()->count() - 1) == "Edit Loadouts..." && bar->count() == 1,
          "the Build Loadouts drop-down sits above the results panel, with Default and Edit Loadouts...");
    if (!bar || !undo) return;
    bar->addNew(true);
    QApplication::processEvents();
    check(bar->count() == 2 && bar->active() == 1 && undo->isEnabled() && w.windowTitle().contains('*'),
          "New Copy adds a loadout, makes it active and marks the build unsaved");
    // Ctrl+1 and Ctrl+Tab by their shortcuts: offscreen, sent key presses reach them or not by which widget has the
    // focus (a sent Ctrl+digit never does), so this checks what each one does, not Qt's key handling.
    auto press = [&w](const QKeySequence& keys) {
        for (QShortcut* sc : w.findChildren<QShortcut*>())
            if (sc->key() == keys) emit sc->activated();
        QApplication::processEvents();
    };
    press(QKeySequence(QKeyCombination(Qt::ControlModifier, Qt::Key_1)));
    const int afterCtrl1 = bar->active();
    press(QKeySequence(QKeyCombination(Qt::ControlModifier, Qt::Key_Tab)));
    check(afterCtrl1 == 0 && bar->active() == 1, "Ctrl+1 switches to the first loadout, Ctrl+Tab to the next");
    emit bar->picker()->activated(bar->picker()->count() - 1);   // Edit Loadouts...
    LoadoutDialog* dialog = nullptr;
    for (QWidget* top : QApplication::topLevelWidgets())
        if (auto* d = qobject_cast<LoadoutDialog*>(top); d && d->isVisible()) dialog = d;
    bar->waitForDps();
    QApplication::processEvents();
    const auto dps = bar->dps();
    bool shown = dialog && dialog->table()->rowCount() == 2;
    for (int r = 0; shown && r < 2; ++r) {
        lines << "     loadout: " + dialog->table()->item(r, 0)->text() + " | " + dialog->table()->item(r, 1)->text() + " | " +
                     dialog->table()->item(r, 2)->text() + " | " + dialog->table()->item(r, 3)->text();
        shown = dps[r] && *dps[r] > 0 && dialog->table()->item(r, 1)->text().endsWith("T");
    }
    check(shown, "Edit Loadouts lists both loadouts with their Full DPS");
    if (dialog) dialog->hide();
    undo->trigger();   // the Ctrl+Tab
    undo->trigger();   // the Ctrl+1
    QApplication::processEvents();
    check(bar->count() == 2 && bar->active() == 1, "Undo takes loadout switches back one at a time");
    undo->trigger();   // New Copy
    QApplication::processEvents();
    check(bar->count() == 1, "Undo takes a new loadout back");
}

// The shared "check this again" amber reads on every theme's window at least as well as the red does (WCAG contrast).
static double contrast(const QColor& a, const QColor& b) { return theme::contrast(a, b); }

// TOB_UITEST_IMPORT_SHOT=<folder>: the window on the Gear tab with an import's checks in each theme
// (import_marks_<theme>.png); the theme and tab are put back after.
static void saveImportShots(QWidget& w, QTabWidget* tabs, int gear) {
    const QString dir = qEnvironmentVariable("TOB_UITEST_IMPORT_SHOT");
    if (dir.isEmpty()) return;
    const int was = tabs->currentIndex();
    const QString wasTheme = theme::current().id;
    tabs->setCurrentIndex(gear);
    for (const theme::Tokens& t : theme::all())
        if (auto* a = w.findChild<QAction*>("theme_" + t.id)) {
            a->trigger();
            QApplication::processEvents();
            w.grab().save(QDir(dir).filePath("import_marks_" + t.id + ".png"));
        }
    if (auto* a = w.findChild<QAction*>("theme_" + wasTheme)) a->trigger();
    tabs->setCurrentIndex(was);
    QApplication::processEvents();
}

// The Main tab's rows (StatRows, owner 2026-12-06): boxes with the App style's corners, none squeezed below its height
// (a list longer than its place scrolls).
static void checkStatRows(QWidget& w, const std::function<void(bool, const QString&)>& check, QStringList& lines, const QString& when) {
    int rows = 0;
    QStringList squeezed;
    for (QFrame* row : w.findChildren<QFrame*>("statRow")) {
        if (!row->isVisible()) continue;
        ++rows;
        // Its full height at its width (a name may wrap in a narrow panel).
        const int full = row->hasHeightForWidth() ? row->heightForWidth(row->width()) : row->sizeHint().height();
        if (row->height() < full) squeezed << QString("%1 of %2 px: %3").arg(row->height()).arg(full).arg(row->findChild<QLabel*>()->text());
    }
    lines << QString("     Main tab rows %1: %2, squeezed %3").arg(when).arg(rows).arg(squeezed.size());
    for (const QString& s : squeezed) lines << "     squeezed " + s;
    check(rows >= 10 && squeezed.isEmpty(), "the Main tab's DPS and defence rows show at full height " + when);
}

// Themes (owner, 2026-12-06): the colours that carry meaning (the amber check colour, errors, DPS gains and losses) read on
// each theme's window and hover cards, and text reads. Arithmetic only, so the window check runs it for every theme; the
// live switching is its own run (checkThemeSwitches), made after a change to a theme (owner: keep the checks quick).
static void checkThemeColours(const std::function<void(bool, const QString&)>& check, QStringList& lines) {
    for (const theme::Tokens& t : theme::all()) {
        lines << QString("     theme %1: check colour %2, error %3, gain %4, loss %5 on the window; gain %6, loss %7 on cards")
                     .arg(t.id)
                     .arg(contrast(t.check, t.window), 0, 'f', 2)
                     .arg(contrast(t.error, t.window), 0, 'f', 2)
                     .arg(contrast(t.gain, t.window), 0, 'f', 2)
                     .arg(contrast(t.loss, t.window), 0, 'f', 2)
                     .arg(contrast(t.gain, t.cardBottom), 0, 'f', 2)
                     .arg(contrast(t.loss, t.cardBottom), 0, 'f', 2);
        check(contrast(t.check, t.window) >= 3.0 && contrast(t.error, t.window) >= 3.0, "the check colour and errors read on the " + t.name + " window");
        check(contrast(t.gain, t.window) >= 3.0 && contrast(t.loss, t.window) >= 3.0 && contrast(t.gain, t.cardBottom) >= 3.0 &&
                  contrast(t.loss, t.cardBottom) >= 3.0,
              "DPS gains and losses read on the " + t.name + " window and cards");
        check(contrast(t.text, t.window) >= 7.0 && contrast(t.muted, t.window) >= 3.0 && contrast(t.cardText, t.cardBottom) >= 7.0 &&
                  contrast(t.cardMuted, t.cardBottom) >= 3.0,
              "text and muted text read on the " + t.name + " window and cards");
    }
}

// TOB_UITEST with TOB_UITEST_THEMES=<id>[,<id>...] or "all": View > Theme and View > App style switch the look at once
// and are saved, for the themes named (the first also in Square and Soft), the Main tab's rows rebuilt at full height;
// then the report is written and the app quits. TOB_UITEST_THEME_SHOT=<folder> saves the window and the Sheet tab in
// each named theme and both styles.
static int checkThemeSwitches(QWidget& w, const QString& report) {
    QTimer::singleShot(1500, &w, [&w, report] {
        QStringList lines;
        auto check = [&lines](bool ok, const QString& what) { lines << QString(ok ? "ok   " : "FAIL ") + what; };
        const QString wasTheme = theme::current().id;
        const theme::Shape wasShape = theme::shape();
        check(theme::saved() == wasTheme && theme::savedShape() == wasShape, "the saved theme and App style are the ones shown");
        checkStatRows(w, check, lines, "at the start");
        const QString shots = qEnvironmentVariable("TOB_UITEST_THEME_SHOT");
        QStringList wanted = qEnvironmentVariable("TOB_UITEST_THEMES").split(',', Qt::SkipEmptyParts);
        if (wanted.contains("all"))
            for (const theme::Tokens& t : theme::all()) wanted << t.id;
        bool first = true;
        for (const theme::Tokens& t : theme::all()) {
            if (!wanted.contains(t.id)) continue;
            auto* action = w.findChild<QAction*>("theme_" + t.id);
            check(action != nullptr, "View > Theme has " + t.name);
            if (!action) continue;
            action->trigger();
            QApplication::processEvents();
            check(theme::current().id == t.id && theme::saved() == t.id && QApplication::palette().color(QPalette::Window) == t.window &&
                      w.palette().color(QPalette::Window) == t.window && action->isChecked(),
                  t.name + " applies at once and is saved");
            // Both App styles on the first theme named (every theme with its screenshots): a switch re-styles the whole window.
            if (shots.isEmpty() && !first) continue;
            first = false;
            for (const theme::Shape shape : {theme::Shape::Square, theme::Shape::Soft}) {
                auto* style = w.findChild<QAction*>("appStyle_" + theme::shapeId(shape));
                check(style != nullptr, "View > App style has " + theme::shapeName(shape));
                if (!style) continue;
                style->trigger();
                QApplication::processEvents();
                const bool square = shape == theme::Shape::Square;
                check(theme::shape() == shape && theme::savedShape() == shape && style->isChecked() &&
                          qApp->styleSheet().contains(square ? "border-radius: 0px" : "border-radius: 4px") &&
                          theme::radius() == (square ? 0 : 6) && theme::pill(20) == (square ? 0 : 10),
                      theme::shapeName(shape) + " applies at once and is saved (" + t.name + ")");
                if (!shots.isEmpty()) {
                    w.grab().save(QDir(shots).filePath("theme_" + t.id + "_" + theme::shapeId(shape) + ".png"));
                    if (auto* results = w.findChild<QTabWidget*>("resultTabs")) {   // and the Sheet tab
                        const int was = results->currentIndex();
                        for (int i = 0; i < results->count(); ++i)
                            if (results->tabText(i) == "Sheet") results->setCurrentIndex(i);
                        QApplication::processEvents();
                        results->grab().save(QDir(shots).filePath("sheet_" + t.id + "_" + theme::shapeId(shape) + ".png"));
                        results->setCurrentIndex(was);
                    }
                }
            }
        }
        if (auto* a = w.findChild<QAction*>("appStyle_" + theme::shapeId(wasShape))) a->trigger();
        if (auto* a = w.findChild<QAction*>("theme_" + wasTheme)) a->trigger();
        QApplication::processEvents();
        check(theme::current().id == wasTheme && theme::shape() == wasShape, "the theme and App style are put back");
        checkStatRows(w, check, lines, "after the switches rebuilt them");
        check(!wanted.isEmpty(), "TOB_UITEST_THEMES names a theme (or all)");
        QFile out(report);
        if (out.open(QIODevice::WriteOnly | QIODevice::Text)) out.write(lines.join('\n').toUtf8() + '\n');
        QApplication::exit(0);
    });
    return QApplication::exec();
}

// An import's checks (owner, 2026-12-04): an amber banner on the tab, the tab's name in amber with an amber "!", until
// the banner is dismissed; the other tabs stay plain.
static void checkImportMarks(QWidget& w, const std::function<void(bool, const QString&)>& check, QStringList& lines) {
    const QColor amber = checkcolour::colour();
    for (const theme::Tokens& t : theme::all()) {
        lines << QString("     check colour %1: contrast %2 on the %3 window").arg(t.check.name()).arg(contrast(t.check, t.window), 0, 'f', 2).arg(t.name);
        check(contrast(t.check, t.window) >= 3.0, "the check colour reads on the " + t.name + " theme");
    }
    auto* window = qobject_cast<MainWindow*>(&w);
    auto* tabs = w.findChild<QTabWidget*>("editTabs");
    int gear = -1, hero = -1;
    for (int i = 0; tabs && i < tabs->count(); ++i) {
        if (tabs->tabText(i) == "Gear") gear = i;
        if (tabs->tabText(i) == "Hero") hero = i;
    }
    check(window && gear >= 0 && hero >= 0, "the editing tabs have Gear and Hero");
    if (!window || gear < 0 || hero < 0) return;
    auto marked = [tabs, amber](int i) {
        return tabs->tabBar()->tabTextColor(i) == amber && !tabs->tabIcon(i).isNull() && !tabs->tabToolTip(i).isEmpty();
    };
    auto plain = [tabs](int i) { return !tabs->tabBar()->tabTextColor(i).isValid() && tabs->tabIcon(i).isNull(); };
    check(plain(gear) && plain(hero), "no tab is marked before an import");
    window->showImportChecks("Gear", {"A line to check by hand"});
    QApplication::processEvents();
    QPushButton* dismiss = tabs->widget(gear)->findChild<QPushButton*>("importDismiss");
    check(marked(gear) && plain(hero) && dismiss && !dismiss->parentWidget()->isHidden(),
          "an import's checks show on their tab, and only that tab is marked in amber");
    saveImportShots(w, tabs, gear);
    if (dismiss) dismiss->click();
    QApplication::processEvents();
    check(plain(gear) && dismiss && dismiss->parentWidget()->isHidden(), "Dismiss hides the checks and clears the tab's mark");
    window->showImportChecks("Hero", {"Another line"});
    window->showImportChecks("Hero", {});
    check(plain(hero), "an import with nothing to check leaves its tab plain");
}

// The Notes tab (owner, 2026-12-06): the open editing tab's notes beside the results, with a formatting bar. Typing is
// one Undo step per pause, each formatting button one step; the notes go into the autosave and the share code, are kept
// per editing tab, and are read back in a safe subset. Everything done here is undone at the end.
static void checkNotes(QWidget& w, QAction* undo, QAction* redo, const std::function<void(bool, const QString&)>& check,
                       QStringList& lines) {
    for (const auto& [name, hex] : NotesPage::colours())
        for (const theme::Tokens& t : theme::all())
            check(contrast(QColor(hex), t.paper) >= 2.9, "the notes' " + name + " reads on the " + t.name + " theme");
    const QString dirty = "<p>x<img src=\"file:///C:/Windows/win.ini\"><a href=\"https://example.com\">link</a> "
                          "<span style=\"color:#123456; font-size:40pt\">y</span><span style=\"color:#d64541\">z</span>"
                          "</p><table><tr><td>cell</td></tr></table>";
    const QString clean = NotesPage::sanitise(dirty);
    lines << "     sanitised note: " + clean;
    check(!clean.contains("img") && !clean.contains("href") && !clean.contains("123456") && !clean.contains("font-size") &&
              !clean.contains("table") && clean.contains("color:#d64541") && clean.contains("link") && !clean.contains("<u>") &&
              clean.endsWith("<p>cell</p>"),
          "a note keeps its text and the tab's colours; pictures, links, tables and other styles are dropped");
    auto* notes = w.findChild<NotesPage*>("notesPage");
    auto* tabs = w.findChild<QTabWidget*>("editTabs");
    auto* results = w.findChild<QTabWidget*>("resultTabs");
    int hero = -1, gear = -1;
    for (int i = 0; tabs && i < tabs->count(); ++i) {
        if (tabs->tabText(i) == "Hero") hero = i;
        if (tabs->tabText(i) == "Gear") gear = i;
    }
    check(notes && results && results->indexOf(notes) >= 0 && hero >= 0 && gear >= 0, "the results panel has a Notes tab");
    if (!notes || !results || results->indexOf(notes) < 0 || hero < 0 || gear < 0) return;
    const int notesTab = results->indexOf(notes);
    auto wait = [](int ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    QTextEdit* edit = notes->editor();
    auto type = [edit](const QString& text) {
        for (const QChar c : text) {
            const bool enter = c == '\n';
            QKeyEvent press(QEvent::KeyPress, enter ? int(Qt::Key_Return) : int(c.toUpper().unicode()), Qt::NoModifier,
                            enter ? QString("\r") : QString(c));
            QApplication::sendEvent(edit, &press);
        }
        QApplication::processEvents();
    };
    auto stored = [edit] { return NotesPage::toStored(*edit->document()); };
    auto press = [notes](const char* name) {
        if (auto* b = notes->findChild<QToolButton*>(name)) b->click();
        QApplication::processEvents();
    };
    const int wasEditTab = tabs->currentIndex(), wasResultTab = results->currentIndex();
    tabs->setCurrentIndex(hero);
    results->setCurrentIndex(notesTab);
    QApplication::processEvents();
    check(notes->tab() == "hero" && notes->findChild<QLabel*>("notesHeading")->text().contains("Hero") &&
              edit->toPlainText().isEmpty() && results->tabText(notesTab) == "Notes",
          "the Notes tab shows the open editing tab's notes (Hero, none yet)");
    edit->setFocus();
    type("Take  Sage\n\nBelt");
    check(w.windowTitle().contains('*') && undo->isEnabled() && results->tabText(notesTab) == "Notes (1)",
          "typing a note marks the build unsaved and the tab counts it");
    wait(1400);   // past the notes' pause (1 s) and an autosave (TOB_AUTOSAVE_MS)
    QFile file(QDir(qEnvironmentVariable("TOB_SETTINGS_DIR")).filePath("autosave.json"));
    nlohmann::json autosave;
    if (file.open(QIODevice::ReadOnly)) autosave = nlohmann::json::parse(file.readAll().toStdString(), nullptr, false);
    std::string heroNote;
    if (autosave.is_object() && autosave.contains("build") && autosave["build"].contains("notes"))
        heroNote = autosave["build"]["notes"].value("hero", "");
    lines << "     hero note: " + QString::fromStdString(heroNote);
    check(heroNote == "<p>Take  Sage</p><p style=\"-qt-paragraph-type:empty\"></p><p>Belt</p>",
          "the autosave holds the note, as typed, as the build's notes.hero");
    if (autosave.is_object()) {
        const QString code = sharecode::encode(autosave["build"]);
        const auto back = sharecode::decode(code);
        lines << QString("     share code with notes: %1 characters").arg(code.size());
        check(back && (*back)["notes"] == autosave["build"]["notes"], "a share code carries the notes");
    }
    edit->selectAll();
    press("notesBold");
    press("notesColourAmber");
    press("notesBullets");
    const QString formatted = stored();
    lines << "     formatted: " + formatted;
    check(formatted.startsWith("<ul><li><b><span style=\"color:#b87a00\">Take  Sage</span></b></li>") &&
              formatted.endsWith("</li></ul>"),
          "Bold, Amber and List format the selection");
    undo->trigger();
    QApplication::processEvents();
    check(!stored().contains("<ul>") && stored().contains("color:#b87a00"), "Undo takes back one formatting button");
    redo->trigger();
    QApplication::processEvents();
    check(stored() == formatted, "Redo brings it back");
    edit->selectAll();
    press("notesClear");
    check(stored() == "<p>Take  Sage</p><p style=\"-qt-paragraph-type:empty\"></p><p>Belt</p>",
          "Clear formatting leaves plain text");
    undo->trigger();
    for (int i = 0; i < 3; ++i) undo->trigger();   // List, Amber, Bold
    QApplication::processEvents();
    const QString plain = stored();
    undo->trigger();   // the typing
    QApplication::processEvents();
    check(plain == heroNote.c_str() && edit->toPlainText().isEmpty() && results->tabText(notesTab) == "Notes",
          "the typed note was one Undo step");
    for (int i = 0; i < 4; ++i) redo->trigger();
    QApplication::processEvents();
    check(stored() == formatted, "Redo brings the note and its formatting back");
    tabs->setCurrentIndex(gear);
    QApplication::processEvents();
    auto* others = notes->findChild<QLabel*>("notesOthers");
    check(notes->tab() == "gear" && edit->toPlainText().isEmpty() && others && others->text().endsWith("Hero"),
          "the Gear tab has notes of its own, and the other tabs' notes are named");
    type("Gear note");
    wait(1100);
    tabs->setCurrentIndex(hero);
    QApplication::processEvents();
    check(stored() == formatted && results->tabText(notesTab) == "Notes (2)", "back on Hero, its note is as it was");
    for (int i = 0; i < 5; ++i) undo->trigger();   // the Gear note, List, Amber, Bold, the Hero note
    QApplication::processEvents();
    check(notes->notedTabs() == 0 && results->tabText(notesTab) == "Notes", "Undo takes every note back");
    tabs->setCurrentIndex(wasEditTab);
    results->setCurrentIndex(wasResultTab);
    QApplication::processEvents();
}

// The Summary tab's hovers: each kind of picture (by section) shows its source tab's card, a new window, while hovered.
static void checkSummaryHovers(QWidget& w, SummaryPage* page, const std::function<void(bool, const QString&)>& check,
                               QStringList& lines) {
    auto shownWindows = [&w] {
        int n = 0;
        for (QWidget* top : QApplication::topLevelWidgets()) n += top != &w && top->isVisible() ? 1 : 0;
        return n;
    };
    QStringList missing;
    for (QFrame* section : page->findChildren<QFrame*>("summarySection")) {
        auto* head = section->findChild<QLabel*>("summaryJump");
        const QString tab = head ? head->property("tab").toString() : QString();
        QWidget* target = nullptr;
        for (QWidget* c : section->findChildren<QWidget*>("summaryHover"))
            if (!target && (c->findChild<QLabel*>() || c->property("hoverPoint").isValid()) && c->toolTip().isEmpty() && tab != "Config")
                target = c;
        for (ItemTile* tile : section->findChildren<ItemTile*>("summaryGear"))
            if (!target && tile->id() > 0) target = tile;
        if (!target) continue;
        for (QWidget* top : QApplication::topLevelWidgets())
            if (top != &w && top->isVisible()) top->hide();   // the last section's card, still fading out
        const int before = shownWindows();
        if (auto* tile = qobject_cast<ItemTile*>(target)) emit tile->hovered();
        else {
            // The slate board's card needs the pointer on a slate (its "hoverPoint").
            const QVariant point = target->property("hoverPoint");
            const QPointF at = point.isValid() ? QPointF(point.toPoint()) : QPointF(target->width() / 2.0, target->height() / 2.0);
            QEnterEvent enter(at, at, target->mapToGlobal(at));
            QApplication::sendEvent(target, &enter);
        }
        QApplication::processEvents();
        const int after = shownWindows();
        // Dev: TOB_SUMMARY_SHOT=<folder> saves each card shown (the DPS lines worked out first) and the page.
        if (const QString dir = qEnvironmentVariable("TOB_SUMMARY_SHOT"); !dir.isEmpty()) {
            page->waitForDps();
            QApplication::processEvents();
            for (QWidget* top : QApplication::topLevelWidgets())
                if (top != &w && top->isVisible()) top->grab().save(QDir(dir).filePath("summary_card_" + tab + ".png"));
            if (QWidget* content = page->findChild<QWidget*>("summaryContent")) content->grab().save(QDir(dir).filePath("summary.png"));
            page->grab().save(QDir(dir).filePath("summary_page.png"));   // with the bar above it
        }
        QEvent leave(QEvent::Leave);
        if (auto* tile = qobject_cast<ItemTile*>(target)) emit tile->left();
        else QApplication::sendEvent(target, &leave);
        QApplication::processEvents();
        lines << QString("     Summary hover (%1): %2 card window(s) shown").arg(tab).arg(after - before);
        if (after <= before) missing << tab;
    }
    page->waitForDps();
    check(missing.isEmpty(), "hovering the Summary's pictures shows their tabs' cards" +
                                 (missing.isEmpty() ? QString() : " (none for " + missing.join(", ") + ")"));
}

// The Summary tab (owner, 2026-12-06): the first editing tab, left of Hero, the one a build opens on; it shows every tab
// in short and edits nothing (no boxes or buttons; clicking, double-clicking and right-clicking its pictures leave the
// build as it was); its pictures show their tabs' cards; a section's title opens its tab.
// The Summary's layout (owner, 2026-12-06): a click on a section's title bar folds it to that bar and back, a hidden
// section is left out until shown again, and both are kept in the app's settings, not the build.
static void checkSummaryLayout(QWidget& w, QAction* undo, const std::function<void(bool, const QString&)>& check) {
    auto* page = w.findChild<SummaryPage*>("summaryPage");
    if (!page) return;
    auto box = [page](const QString& tab) -> QFrame* {
        for (QFrame* f : page->findChildren<QFrame*>())
            if ((f->objectName() == "summarySection" || f->objectName() == "summaryConfig") && f->property("tab") == tab) return f;
        return nullptr;
    };
    auto bodyShown = [&box, page](const QString& tab) {
        QFrame* f = box(tab);
        QWidget* body = f ? f->findChild<QWidget*>("summaryBody") : nullptr;
        return body && body->isVisibleTo(page);
    };
    const bool undoBefore = undo->isEnabled();
    QFrame* skills = box("Skills");
    QWidget* head = skills ? skills->findChild<QWidget*>("summaryHeader") : nullptr;
    bool folded = false, unfolded = false;
    if (head) {
        auto click = [&head] {   // the title bar of the page as drawn now (each click draws it anew)
            for (QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                const QPointF at(4, head->height() / 2.0);
                QMouseEvent e(type, at, head->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(head, &e);
            }
            QApplication::processEvents();
        };
        click();
        folded = page->sectionCollapsed("Skills") && box("Skills") && !bodyShown("Skills") &&
                 QSettings().value("summaryCollapsed").toStringList().contains("Skills");
        head = box("Skills") ? box("Skills")->findChild<QWidget*>("summaryHeader") : nullptr;
        if (head) click();
        unfolded = !page->sectionCollapsed("Skills") && bodyShown("Skills");
    }
    check(folded && unfolded, "a click on a Summary section's title bar folds it to the bar, and again unfolds it (kept in the settings)");
    // The x box at the title bar's right hides it.
    if (QWidget* close = box("Pactspirits") ? box("Pactspirits")->findChild<QWidget*>("summaryClose") : nullptr) {
        for (QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            const QPointF at(close->width() / 2.0, close->height() / 2.0);
            QMouseEvent e(type, at, close->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(close, &e);
        }
        QApplication::processEvents();
    }
    auto showBox = [page](const QString& tab) -> QCheckBox* {
        for (QCheckBox* b : page->findChildren<QCheckBox*>("summaryShow"))
            if (b->property("tab") == tab) return b;
        return nullptr;
    };
    const QStringList hiddenNow = QSettings().value("summaryHidden").toStringList();
    const bool gone = !box("Pactspirits") && hiddenNow.contains("Pactspirits") && hiddenNow.contains("Config") && showBox("Pactspirits") &&
                      !showBox("Pactspirits")->isChecked();
    // The bar's box shows it again, and unticked hides it.
    if (QCheckBox* b = showBox("Pactspirits")) b->setChecked(true);
    const bool back = box("Pactspirits") != nullptr;
    if (QCheckBox* b = showBox("Hero")) b->setChecked(false);
    check(back && !box("Hero") && page->sectionHidden("Hero"), "the Summary's bar of boxes shows and hides its sections");
    page->showAllSections();
    check(box("Config") != nullptr, "the Summary's hidden-at-first Config shows again with the hidden sections");
    check(gone && box("Pactspirits") && bodyShown("Pactspirits") && undo->isEnabled() == undoBefore,
          "a Summary section's x box hides it, left out until shown again, and neither changes the build");
}

static void checkSummary(QWidget& w, QAction* undo, const std::function<void(bool, const QString&)>& check, QStringList& lines) {
    auto* tabs = w.findChild<QTabWidget*>("editTabs");
    auto* page = w.findChild<SummaryPage*>("summaryPage");
    check(tabs && page && tabs->widget(0) == page && tabs->tabText(0) == "Summary" && tabs->tabText(1) == "Hero",
          "Summary is the first editing tab, left of Hero");
    if (!tabs || !page) return;
    check(tabs->currentWidget() == page, "the window opens a build on its Summary tab");
    tabs->setCurrentWidget(page);
    page->refreshNow();
    QApplication::processEvents();
    QStringList sections;
    for (QLabel* head : page->findChildren<QLabel*>("summaryJump")) sections << head->property("tab").toString();
    const auto hovers = page->findChildren<QWidget*>("summaryHover");
    const auto tiles = page->findChildren<ItemTile*>("summaryGear");
    int worn = 0;
    for (ItemTile* t : tiles) worn += t->id() > 0 ? 1 : 0;
    lines << QString("     Summary: %1; %2 pictures, %3 of 10 gear slots worn").arg(sections.join(", ")).arg(hovers.size()).arg(worn);
    QStringList sorted = sections;   // their order follows the columns the page's width takes
    sorted.sort();
    check(sorted == QStringList({"Follower", "Gear", "Hero", "Pactspirits", "Skills", "Slates", "Talents"}) && page->sectionHidden("Config") &&
              hovers.size() > 20 && tiles.size() == 10 && worn == 9,
          "the Summary shows every tab in short, Config hidden at first (Mia_Sage_2: her 9 worn items among them)");
    int editors = 0;
    const QWidget* layoutBar = page->findChild<QWidget*>("summaryBar");   // its boxes show and hide sections, not the build
    for (QWidget* c : page->findChildren<QWidget*>())
        if (!layoutBar || !layoutBar->isAncestorOf(c))
        editors += qobject_cast<QAbstractButton*>(c) || qobject_cast<QLineEdit*>(c) || qobject_cast<QTextEdit*>(c) ||
                           qobject_cast<QPlainTextEdit*>(c) || qobject_cast<QComboBox*>(c) || qobject_cast<QAbstractSpinBox*>(c)
                       ? 1 : 0;
    const bool undoBefore = undo->isEnabled();
    const QString title = w.windowTitle();
    std::vector<QWidget*> targets(hovers.begin(), hovers.end());
    targets.insert(targets.end(), tiles.begin(), tiles.end());
    for (QWidget* target : targets)
        for (QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease, QEvent::MouseButtonDblClick})
            for (Qt::MouseButton button : {Qt::LeftButton, Qt::RightButton}) {
                const QPointF at(target->width() / 2.0, target->height() / 2.0);
                QMouseEvent e(type, at, target->mapToGlobal(at), button, button, Qt::NoModifier);
                QApplication::sendEvent(target, &e);
            }
    QApplication::processEvents();
    for (QWidget* top : QApplication::topLevelWidgets())
        if (qobject_cast<QMenu*>(top) && top->isVisible()) top->hide();
    check(editors == 0 && tiles.size() == 10 && !tiles[0]->acceptDrops() && undo->isEnabled() == undoBefore &&
              w.windowTitle() == title && tabs->currentWidget() == page,
          "nothing on the Summary edits the build: no boxes or buttons, and clicking its pictures changes nothing");
    checkSummaryHovers(w, page, check, lines);
    checkSummaryLayout(w, undo, check);
    QLabel* gear = nullptr;
    for (QLabel* head : page->findChildren<QLabel*>("summaryJump"))
        if (head->property("tab") == "Gear") gear = head;
    if (gear) emit gear->linkActivated("Gear");
    check(gear && tabs->tabText(tabs->currentIndex()) == "Gear", "a Summary section's title opens its tab");
    tabs->setCurrentWidget(page);
}

// Import from Game on a Hero Memory inventory and on the Slates tab: each lists only its own kind (the slate and the
// memory searched after the gear) and adds the ticked one to its inventory, one Undo step.
static void checkGameItemsTabs(QWidget& w, QAction* undo, int first, const std::function<void(bool, const QString&)>& check) {
    auto* hero = w.findChild<HeroEditor*>();
    auto* slates = w.findChild<SlateEditor*>();
    QDialog* progress = hero ? hero->memoryInventoryDialog(2) : nullptr;
    QPushButton* fromGame = nullptr;
    for (QPushButton* b : progress ? progress->findChildren<QPushButton*>() : QList<QPushButton*>())
        if (b->text() == "Import from Game...") fromGame = b;
    check(hero && slates && fromGame, "Import from Game: a Hero Memory inventory and the Slates tab have the button");
    if (!hero || !slates || !fromGame) return;
    // The hover cards of a slate and a memory that are not in the build.
    const auto& items = qobject_cast<MainWindow*>(&w)->gameItems();
    const ItemCard card = slates->cardFor(items[static_cast<std::size_t>(first + 2)].item);
    hero->showCardFor(items[static_cast<std::size_t>(first + 3)].item, {"a check"}, QRect(100, 100, 40, 40));
    hero->hideCard();
    check(card.name == "Goddess of Deception's Divinity (L)" && card.rows.size() == 5,
          "Import from Game: a price-checked slate's card, with its five talent nodes");
    auto pickAndAdd = [](int index, int& shown) {
        QTimer::singleShot(0, [index, &shown] {
            auto* dialog = qobject_cast<GameItemsDialog*>(QApplication::activeModalWidget());
            shown = dialog ? dialog->shown() : -1;
            if (!dialog) return;
            dialog->pick(index, true);
            dialog->accept();
        });
    };
    const int memoriesBefore = hero->inventoryTilesForTest(2);
    int shown = -1;
    pickAndAdd(first + 3, shown);
    fromGame->click();
    hero->memoryInventoryDialog(2);   // its tiles again (the dialog is not shown here)
    check(shown == 11 && hero->inventoryTilesForTest(2) == memoriesBefore + 1,
          "Import from Game on a memory inventory lists the price-checked memory and adds it");
    undo->trigger();
    hero->memoryInventoryDialog(2);   // the inventory as the build has it now
    check(hero->inventoryTilesForTest(2) == memoriesBefore, "Import from Game: one Undo takes the memory back");
    hero->memoryInventoryDialog(2)->close();
    const int slatesBefore = static_cast<int>(slates->inventoryForTest().size());
    shown = -1;
    pickAndAdd(first + 2, shown);
    emit slates->importFromGame();
    check(shown == 13 && slates->inventoryForTest().size() == slatesBefore + 1 &&
              slates->inventoryForTest().contains("Goddess of Deception's Divinity (L)"),
          "Import from Game on the Slates tab lists the price-checked slate and adds it");
    undo->trigger();
    check(static_cast<int>(slates->inventoryForTest().size()) == slatesBefore, "Import from Game: one Undo takes the slate back");
}

// Import from Game on the Follower tab: a price-checked Tartarus skill goes into the open slot with its supports, only
// where it fits (a Lone Wolf skill on a Lone Wolf follower); one Undo step each.
static void checkGameItemsFollower(QWidget& w, QAction* undo, int first, const std::function<void(bool, const QString&)>& check) {
    auto* follower = w.findChild<FollowerEditor*>();
    if (!follower) return;
    const QString before = follower->followerName();
    follower->chooseFollower(0, "Tartarus: Thunder Spike III");   // Selene, a Lone Wolf
    follower->openSlot(1);
    auto equip = [&](int index) {
        int shown = -1;
        QTimer::singleShot(0, [index, &shown] {
            auto* dialog = qobject_cast<GameItemsDialog*>(QApplication::activeModalWidget());
            shown = dialog ? dialog->shown() : -1;
            if (!dialog) return;
            dialog->pick(index, true);
            dialog->accept();
        });
        emit follower->importFromGame();
        return shown;
    };
    const int shown = equip(first + 16);   // Tartarus: Frost Spike III
    const bool equipped = follower->slotSkills().value(1) == "Tartarus: Frost Spike III";
    follower->openSlot(2);
    equip(first + 15);   // Origin Tartarus: Ice Shot III, a Witch Rat skill
    check(shown == 6 && equipped && follower->slotSkills().value(2) != "Origin Tartarus: Ice Shot III",
          "Import from Game on the Follower tab equips a price-checked Tartarus skill in the open slot, only where it fits");
    follower->openSlot(-1);
    equip(first + 14);   // the Legendary Witch Rat letter
    check(follower->followerName() == "Witch Rat Follower" && follower->slotSkills().value(0) == "Tartarus: Swift Shadow Raid III",
          "Import from Game: a price-checked follower becomes the follower, with its Initial Skill");
    undo->trigger();
    undo->trigger();
    undo->trigger();
    follower->openSlot(-1);
    check(follower->followerName() == before, "Import from Game: Undo takes the equipped skill and the follower change back");
}

// After the Undo checks: the Summary tab, selections kept, the Dummy tab, Build Loadouts.
// Import from Game (owner, 2026-12-06): price checks the game writes to its log while the app is open (the owner's two
// searches, tests/gamelog/price_checks.log, written in two goes as the game does) fill a list the Gear tab's Import from
// Game adds from (its gear only), ticked items in one Undo step; a search still being written waits. The list is never
// in the build.
static void checkGameItems(QWidget& w, QAction* undo, const std::function<void(bool, const QString&)>& check, QStringList& lines) {
    auto* window = qobject_cast<MainWindow*>(&w);
    auto* gear = w.findChild<GearEditor*>();
    QString fixture;
    for (QDir dir(QCoreApplication::applicationDirPath()); fixture.isEmpty(); dir.cdUp()) {
        if (dir.exists("tests/gamelog/price_checks.log")) fixture = dir.filePath("tests/gamelog/price_checks.log");
        if (dir.isRoot()) break;
    }
    QFile source(fixture);
    check(window && gear && window->gameLogWatcher() && source.open(QIODevice::ReadOnly), "Import from Game: the window reads the game's log, and the fixture log is found");
    if (!window || !gear || !window->gameLogWatcher() || !source.isOpen()) return;
    const QByteArray searches = source.readAll();
    // A game folder of the check's own: TOB_SETTINGS_DIR keeps the owner's settings untouched.
    QDir settingsDir(qEnvironmentVariable("TOB_SETTINGS_DIR"));
    settingsDir.mkpath("game");
    QSettings settings;
    const QVariant folderBefore = settings.value("gameLogDir");
    settings.setValue("gameLogDir", settingsDir.filePath("game"));
    QFile log(settingsDir.filePath("game/UE_game.log"));
    log.open(QIODevice::WriteOnly | QIODevice::Truncate);
    log.write("[2026.12.06-14.00.00:000][  0]LogInit: a price check made before the app opened is not read\n");
    log.flush();
    window->gameLogWatcher()->poll();   // the log's end, where reading starts
    const std::size_t before = window->gameItems().size();
    const int split = searches.indexOf("----Socket SendMessage End----") - 200;   // the first search, half written
    log.write(searches.left(split));
    log.flush();
    window->gameLogWatcher()->poll();
    check(window->gameItems().size() == before, "Import from Game: a search still being written waits");
    log.write(searches.mid(split));
    log.flush();
    window->gameLogWatcher()->poll();
    const auto& items = window->gameItems();
    const bool read = items.size() == before + 42 && items[before + 31].item.value("name", "") == "Ralph's Laws" && items[before + 33].item.value("name", "") == "Memory of Progress" && items[before + 15].item.value("name", "") == "Origin Tartarus: Ice Shot III" && items[before + 8].item.value("name", "") == "Nether King's Divinity" && items[before + 5].item.value("name", "") == "Fallen Starlight (Lv86)" && items[before + 4].item.value("name", "") == "Memory of Progress" && items[before].item.value("name", "") == "Dark Gaze Scepter" &&
                      items[before + 1].item.value("name", "") == "Coldness Tracer's Tear" && items[before].notes.isEmpty() &&
                      items[before + 2].item.value("name", "") == "Goddess of Deception's Divinity (L)" &&
                      items[before + 3].item.value("name", "") == "Memory of Progress";
    lines << QString("     price-checked: %1 item(s)").arg(items.size() - before);
    check(read, "Import from Game: the price checks become a Dark Gaze Scepter, a Coldness Tracer's Tear, a Goddess of "
                "Deception slate and two Memories of Progress");
    log.close();
    settings.setValue("gameLogDir", folderBefore);
    if (!read) return;
    const int inventoryBefore = static_cast<int>(gear->inventoryLabels().size());
    int shown = -1;
    QTimer::singleShot(0, [&] {
        auto* dialog = qobject_cast<GameItemsDialog*>(QApplication::activeModalWidget());
        shown = dialog ? dialog->shown() : -1;
        if (!dialog) return;
        dialog->pick(static_cast<int>(before), true);
        dialog->pick(static_cast<int>(before) + 1, true);
        // Dev: TOB_UITEST_IMPORT_SHOT=<folder> also saves the list as shown.
        if (const QString dir = qEnvironmentVariable("TOB_UITEST_IMPORT_SHOT"); !dir.isEmpty()) {
            QApplication::processEvents();
            dialog->grab().save(QDir(dir).filePath("import_from_game.png"));
        }
        dialog->accept();
    });
    emit gear->importFromGame();
    check(shown == 12 && static_cast<int>(gear->inventoryLabels().size()) == inventoryBefore + 2 &&
              items[before].added && items[before + 1].added,
          "Import from Game lists the price-checked items and adds the ticked ones to the inventory");
    undo->trigger();
    check(static_cast<int>(gear->inventoryLabels().size()) == inventoryBefore, "Import from Game: one Undo takes both items back");
    checkGameItemsTabs(w, undo, static_cast<int>(before), check);
    checkGameItemsFollower(w, undo, static_cast<int>(before), check);
}

static void checkTabs(QWidget& w, QAction* undo, QAction* redo, const std::function<void(bool, const QString&)>& check,
                      QStringList& lines) {
    checkSummary(w, undo, check, lines);
    checkSelectionKept(w, undo, redo, check);
    checkDummyTab(w, check, lines);
    checkLoadouts(w, undo, check, lines);
    checkNotes(w, undo, redo, check, lines);
    checkFeedback(w, check, lines);
    checkUpdates(w, check, lines);
    checkImportMarks(w, check, lines);
    checkGameItems(w, undo, check, lines);
    checkThemeColours(check, lines);
    checkStatRows(w, check, lines, "as opened");
}

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setOrganizationName("TorchOfBuilding");
    QApplication::setApplicationName("TorchOfBuilding");
    QIcon icon;
    for (int size : {16, 24, 32, 48, 64, 128, 256}) icon.addFile(QString(":/icon/TorchOfBuilding_%1.png").arg(size));
    QApplication::setWindowIcon(icon);
    if (linkhandler::beforeWindow()) return 0;   // TOB_SETTINGS_DIR; a link handed to the open window
    MainWindow w;
    w.resize(1280, 800);
    // Dev: TOB_SHOT_SIZE=<width>x<height> for screenshots of a bigger window.
    if (const QStringList size = qEnvironmentVariable("TOB_SHOT_SIZE").split('x'); size.size() == 2)
        w.resize(size[0].toInt(), size[1].toInt());
    w.show();
    // Dev: TOB_CLOSE_AFTER_MS=<ms> closes the window as its X button does, to check the app then exits (a closed app
    // was once left running with no window, 2026-10-31). TOB_CLOSE_GEAR=1 first hovers the Gear tab's items.
    if (const int ms = qEnvironmentVariableIntValue("TOB_CLOSE_AFTER_MS"); ms > 0)
        QTimer::singleShot(ms, &w, [&w] {
            if (qEnvironmentVariableIsSet("TOB_CLOSE_GEAR"))
                if (auto* gear = w.findChild<GearEditor*>()) {
                    for (QTabWidget* tabs : w.findChildren<QTabWidget*>())
                        for (int i = 0; i < tabs->count(); ++i)
                            if (tabs->tabText(i) == "Gear") tabs->setCurrentIndex(i);
                    for (ItemTile* tile : gear->findChildren<ItemTile*>()) {
                        emit tile->hovered();
                        QApplication::processEvents();
                    }
                }
            w.close();
        });
    // Dev: TOB_SHOT=<folder> saves the window once per results tab (Sheet with its first stats opened), then quits.
    if (const QString dir = qEnvironmentVariable("TOB_SHOT"); !dir.isEmpty()) {
        QTimer::singleShot(1500, &w, [&w, dir] {
            // TOB_SHOT_EDIT=<tab> shows that editing tab (Talents, Gear, ...) beside the results.
            if (const QString edit = qEnvironmentVariable("TOB_SHOT_EDIT"); !edit.isEmpty())
                for (QTabWidget* tabs : w.findChildren<QTabWidget*>())
                    if (tabs->objectName() == "editTabs")
                        for (int i = 0; i < tabs->count(); ++i)
                            if (tabs->tabText(i) == edit) tabs->setCurrentIndex(i);
            // On the Gear tab, also the hover cards of the first worn and the first inventory items.
            if (qEnvironmentVariable("TOB_SHOT_EDIT") == "Gear")
                if (auto* gear = w.findChild<GearEditor*>()) {
                    // Each card twice: as usual (gear_card_N) and in the Details view (gear_details_N).
                    int shot = 0;
                    auto* popup = gear->findChild<ItemCardPopup*>();
                    const bool details = popup && popup->details();
                    for (ItemTile* tile : gear->findChildren<ItemTile*>()) {
                        if (tile->id() <= 0 || !popup) continue;
                        ++shot;
                        for (const bool on : {false, true}) {
                            popup->setDetails(on);
                            emit tile->hovered();
                            QApplication::processEvents();
                            if (popup->isVisible())
                                popup->grab().save(QDir(dir).filePath(QString(on ? "gear_details_%1.png" : "gear_card_%1.png").arg(shot)));
                        }
                        if (shot >= 12) break;
                    }
                    if (popup) popup->setDetails(details);
                    // The New item wizard: its slots (wizard_1), INT Helmet's rare bases (wizard_2) and a base's card
                    // (wizard_card).
                    NewItemWizard wizard(gear->craftData(), [gear](const nlohmann::json& item) { return gear->cardForItem(item); });
                    wizard.show();
                    QApplication::processEvents();
                    wizard.grab().save(QDir(dir).filePath("wizard_1.png"));
                    wizard.chooseSlot("Helmet");
                    wizard.chooseType("INT Helmet");
                    wizard.chooseRarity("Rare");
                    QApplication::processEvents();
                    wizard.grab().save(QDir(dir).filePath("wizard_2.png"));
                    for (ItemTile* tile : wizard.findChildren<ItemTile*>())
                        if (tile->isVisible() && tile->toolTip() == wizard.itemNames().value(0)) {
                            emit tile->hovered();
                            QApplication::processEvents();
                            if (auto* card = wizard.findChild<ItemCardPopup*>(); card && card->isVisible())
                                card->grab().save(QDir(dir).filePath("wizard_card.png"));
                        }
                    wizard.chooseSlot("Weapon");
                    wizard.chooseHand("One-Handed");
                    wizard.chooseType("Wand");
                    wizard.chooseRarity("Legendary");
                    QApplication::processEvents();
                    wizard.grab().save(QDir(dir).filePath("wizard_3.png"));
                    // The Crafter's board on a Headless Cleric Wand with a few affixes (crafter_1), on its Ultimate tab.
                    wizard.chooseRarity("Rare");
                    wizard.chooseItem("Headless Cleric Wand");
                    CraftDialog craft(gear->craftData(), wizard.craftSlot(), wizard.item());
                    craft.resize(1280, 860);
                    craft.show();
                    for (const auto& [slot, start] : {std::pair{0, "+(28-180) Max Mana"}, std::pair{3, "+("}})
                        for (const auto& p : craft.possibleAffixes(slot))
                            if (p.enabled && p.text.startsWith(start)) {
                                craft.setAffix(slot, p.family);
                                break;
                            }
                    craft.selectSlot(1);
                    QApplication::processEvents();
                    craft.grab().save(QDir(dir).filePath("crafter_1.png"));
                    craft.selectSlot(0);   // a filled slot: its roll under the tabs (crafter_3)
                    QApplication::processEvents();
                    craft.grab().save(QDir(dir).filePath("crafter_3.png"));
                    // A Vorax chest's Organ Grafts tab, Silent Avowal chosen (crafter_4).
                    CraftDialog limb(gear->craftData(), "Chest",
                                     {{"slot", "Chest"}, {"craft", {{"kind", "vorax"}, {"type", "Vorax Limb: Chest"}, {"ilvl", 100}}}});
                    limb.resize(1280, 860);
                    limb.show();
                    limb.selectSlot(0);
                    limb.setPickerTab(3);
                    limb.chooseOrgan("Silent Avowal");
                    QApplication::processEvents();
                    limb.grab().save(QDir(dir).filePath("crafter_4.png"));
                    limb.hide();
                    // The picture's hover card (crafter_card).
                    craft.setCardMaker([gear](const nlohmann::json& item) { return gear->cardForItem(item); });
                    craft.showPreview();
                    QApplication::processEvents();
                    if (craft.preview()->isVisible()) craft.preview()->grab().save(QDir(dir).filePath("crafter_card.png"));
                    craft.preview()->hide();
                    // A legendary's board (crafter_2): Malign Embrace, its third line chosen.
                    wizard.chooseSlot("Helmet");
                    wizard.chooseType("INT Helmet");
                    wizard.chooseRarity("Legendary");
                    wizard.chooseItem("Malign Embrace");
                    CraftDialog legendary(gear->craftData(), wizard.craftSlot(), wizard.item());
                    legendary.resize(1100, 800);
                    legendary.show();
                    legendary.selectLegendaryLine(3);
                    QApplication::processEvents();
                    legendary.grab().save(QDir(dir).filePath("crafter_2.png"));
                }
            // On the Talents tab, also each Talent Page on its own.
            if (qEnvironmentVariable("TOB_SHOT_EDIT") == "Talents") {
                // The page list's buttons: checkable, one at a time, 230 x 58 (TalentEditor), top to bottom.
                std::vector<QPushButton*> pages;
                for (QPushButton* b : w.findChildren<QPushButton*>())
                    if (b->isCheckable() && b->autoExclusive() && b->width() == 230 && b->height() == 58) pages.push_back(b);
                std::sort(pages.begin(), pages.end(), [](QPushButton* a, QPushButton* b) { return a->y() < b->y(); });
                for (std::size_t i = 0; i < pages.size(); ++i) {
                    pages[i]->click();
                    QApplication::processEvents();
                    w.grab().save(QDir(dir).filePath(QString("talents_%1.png").arg(i + 1)));
                }
            }
            for (QTabWidget* tabs : w.findChildren<QTabWidget*>()) {
                if (tabs->count() == 0 || tabs->tabText(0) != "Main") continue;
                for (int i = 0; i < tabs->count(); ++i) {
                    tabs->setCurrentIndex(i);
                    // TOB_SHOT_GROUP=<name> opens that Sheet group's stats instead and scrolls to it.
                    const QString group = qEnvironmentVariable("TOB_SHOT_GROUP");
                    if (auto* tree = tabs->currentWidget()->findChild<QTreeWidget*>(); tree && tabs->tabText(i) == "Sheet")
                        for (int g = group.isEmpty() ? 1 : 0; g < tree->topLevelItemCount() && (!group.isEmpty() || g < 2); ++g) {
                            QTreeWidgetItem* top = tree->topLevelItem(g);
                            if (!group.isEmpty() && top->text(0) != group) continue;
                            for (int c = 0; c < top->childCount() && (c < 1 || !group.isEmpty()); ++c) {
                                QTreeWidgetItem* stat = top->child(c);
                                stat->setExpanded(true);
                                for (int k = 0; k < stat->childCount() && k < 2; ++k) stat->child(k)->setExpanded(true);
                            }
                            if (!group.isEmpty()) tree->scrollToItem(top, QAbstractItemView::PositionAtTop);
                        }
                    QApplication::processEvents();
                    w.grab().save(QDir(dir).filePath(QString("tab_%1.png").arg(tabs->tabText(i))));
                }
            }
            // The toolbar's drop-downs, each menu on its own.
            for (QToolButton* button : w.findChildren<QToolButton*>())
                if (QMenu* menu = button->menu()) {
                    menu->ensurePolished();
                    menu->adjustSize();
                    menu->grab().save(QDir(dir).filePath(QString("menu_%1.png").arg(button->text().remove('/').simplified())));
                }
            if (!qEnvironmentVariableIsSet("TOB_SHOT_IMPORT")) {
                QApplication::quit();
                return;
            }
            // Dev: TOB_SHOT_IMPORT=1 also saves the "Import from game..." dialog, imports the ticked parts (the settings'
            // game folder) and saves the summary and each editing tab with its banner.
            auto* poll = new QTimer(&w);
            auto step = std::make_shared<int>(0);
            QObject::connect(poll, &QTimer::timeout, &w, [&w, dir, poll, step] {
                auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (!dialog) return;
                dialog->grab().save(QDir(dir).filePath(*step == 0 ? "import_dialog.png" : "import_result.png"));
                dialog->accept();
                if (++*step < 2) return;
                poll->stop();
                QTimer::singleShot(500, &w, [&w, dir] {
                    for (QTabWidget* tabs : w.findChildren<QTabWidget*>()) {
                        if (tabs->objectName() != "editTabs") continue;
                        for (int i = 0; i < tabs->count(); ++i) {
                            tabs->setCurrentIndex(i);
                            QApplication::processEvents();
                            w.grab().save(QDir(dir).filePath(QString("imported_%1.png").arg(tabs->tabText(i))));
                        }
                    }
                    QCoreApplication::exit(0);   // not quit(): closing would ask about the unsaved import
                });
            });
            poll->start(300);
            for (QAction* action : w.findChildren<QAction*>())
                if (action->text() == "Import from game...") {
                    action->trigger();
                    break;
                }
        });
    }
    // Dev: TOB_UITEST=<report file> drives the window (run offscreen, with TOB_SETTINGS_DIR and a short TOB_AUTOSAVE_MS):
    // an edit, Undo and Redo, the search boxes, the recent list and the autosave, then writes ok/FAIL lines and quits.
    if (const QString report = qEnvironmentVariable("TOB_UITEST"); !report.isEmpty()) {
        auto* lines = new QStringList;
        auto check = [lines](bool ok, const QString& what) { *lines << QString(ok ? "ok   " : "FAIL ") + what; };
        auto action = [&w](const QString& text) -> QAction* {
            for (QAction* a : w.findChildren<QAction*>())
                if (a->text() == text) return a;
            return nullptr;
        };
        auto extra = [&w]() -> QPlainTextEdit* { return w.findChild<QPlainTextEdit*>("extraLines"); };   // Custom modifiers
        auto searchBox = [&w](const QString& hintStart) -> QLineEdit* {
            for (QLineEdit* e : w.findChildren<QLineEdit*>())
                if (e->placeholderText().startsWith(hintStart)) return e;
            return nullptr;
        };
        const QString autosave = QDir(qEnvironmentVariable("TOB_SETTINGS_DIR")).filePath("autosave.json");
        auto wait = [](int ms) {
            QEventLoop loop;
            QTimer::singleShot(ms, &loop, &QEventLoop::quit);
            loop.exec();
        };
        // TOB_UITEST_RECOVER: the settings folder holds an autosave ("+7% Cast Speed"); the window comes up with it, unsaved.
        if (qEnvironmentVariableIsSet("TOB_UITEST_RECOVER")) {
            QTimer::singleShot(1500, &w, [=, &w] {
                QPlainTextEdit* box = extra();
                check(box && box->toPlainText() == "+7% Cast Speed" && w.windowTitle().contains('*'),
                      "an autosave left by a crash is offered back and loads unsaved");
                QFile out(report);
                if (out.open(QIODevice::WriteOnly | QIODevice::Text)) out.write(lines->join('\n').toUtf8() + '\n');
                QApplication::exit(0);
            });
            return QApplication::exec();
        }
        if (qEnvironmentVariableIsSet("TOB_UITEST_FRESH") || qEnvironmentVariableIsSet("TOB_UITEST_THEMES")) return checkFreshStart(w, report);
        QTimer::singleShot(1500, &w, [=, &w] {
            QAction* undo = action("Undo");
            QAction* redo = action("Redo");
            QPlainTextEdit* box = extra();
            check(undo && redo && box, "Undo, Redo and the Custom modifiers box exist");
            if (!undo || !redo || !box) return QApplication::quit();
            check(!undo->isEnabled() && !w.windowTitle().contains('*'), "a freshly opened build has nothing to undo");
            const QStringList recent = QSettings().value("recentBuilds").toStringList();
            check(!recent.isEmpty() && recent.first().endsWith("Mia_Sage_2.json"), "the opened build is first in Recent");
            // Calcs shows big numbers as the DPS panel does ("DPS 3.868T"), not as "3.868e+12" (alpha feedback).
            {
                static const QRegularExpression kExponent(R"(\d(?:\.\d+)?e\+?\d)");
                static const QRegularExpression kShortDps(R"(^DPS \d+\.\d+T$)");
                bool exponent = false, shortDps = false;
                for (QTreeWidget* tree : w.findChildren<QTreeWidget*>())
                    for (QTreeWidgetItemIterator it(tree); *it; ++it)
                        for (int c = 0; c < (*it)->columnCount(); ++c) {
                            exponent = exponent || kExponent.match((*it)->text(c)).hasMatch();
                            shortDps = shortDps || kShortDps.match((*it)->text(c)).hasMatch();
                        }
                check(!exponent && shortDps, "Calcs shows big numbers as 3.868T, not 3.868e+12");
            }

            box->setPlainText("+10% Spell Damage");
            wait(700);   // past the recalculation pause: one undo step
            check(undo->isEnabled() && w.windowTitle().contains('*'), "an edit can be undone and marks the build unsaved");
            wait(700);
            check(QFile::exists(autosave), "unsaved changes are autosaved");
            // No window opens while Undo and Redo reload the tabs (alpha feedback, 2026-11-01: "a random pop up every
            // step"): every window shown during them is noted.
            struct ShownWindows : QObject {
                QWidget* main = nullptr;
                QStringList seen;
                bool eventFilter(QObject* o, QEvent* e) override {
                    if (e->type() == QEvent::Show)
                        if (auto* widget = qobject_cast<QWidget*>(o); widget && widget->isWindow() && widget != main)
                        {
                            QString what = QString(widget->metaObject()->className()) + " '" + widget->objectName() + "' " +
                                           QString("%1x%2").arg(widget->width()).arg(widget->height());
                            if (auto* label = qobject_cast<QLabel*>(widget))
                                what += " text '" + label->text().left(60) + "'" +
                                        (label->pixmap().isNull() ? QString() : QString(" with a picture"));
                            if (!widget->toolTip().isEmpty()) what += " tooltip '" + widget->toolTip().left(60) + "'";
                            seen << what;
                        }
                    return false;
                }
            };
            auto* opened = new ShownWindows;
            opened->main = &w;
            qApp->installEventFilter(opened);
            undo->trigger();
            QApplication::processEvents();
            check(box->toPlainText().isEmpty() && !w.windowTitle().contains('*') && redo->isEnabled(),
                  "Undo restores the build as opened (clean again), and Redo is offered");
            check(!QFile::exists(autosave), "the autosave goes once the build is back to its saved state");
            redo->trigger();
            QApplication::processEvents();
            check(box->toPlainText() == "+10% Spell Damage" && w.windowTitle().contains('*') && !redo->isEnabled(),
                  "Redo brings the edit back");
            qApp->removeEventFilter(opened);
            for (const QString& s : opened->seen) *lines << "     shown during Undo/Redo: " + s;
            check(opened->seen.isEmpty(), "no window pops up during Undo and Redo");
            delete opened;
            // Ctrl+Z and Ctrl+Y reach Undo and Redo unless the box with the focus has typing of its own to undo (alpha
            // feedback, 2026-11-01: the keys did nothing). A box takes a key when it accepts its ShortcutOverride.
            {
                auto takes = [](QWidget* target, QKeySequence::StandardKey key) {
                    const QKeySequence seq(key);
                    QKeyEvent e(QEvent::ShortcutOverride, seq[0].key(), seq[0].keyboardModifiers());
                    QApplication::sendEvent(target, &e);
                    return e.isAccepted();
                };
                QWidget* focus = QApplication::focusWidget();
                *lines << "     focus at start: " + QString(focus ? focus->metaObject()->className() : "none");
                QAbstractSpinBox* spin = nullptr;
                for (QAbstractSpinBox* s : w.findChildren<QAbstractSpinBox*>())
                    if (!s->isReadOnly()) spin = s;
                QLineEdit* search = searchBox("Search");
                bool ok = spin && search;
                if (spin) {
                    spin->setFocus();
                    ok = ok && !takes(spin, QKeySequence::Undo) && !takes(spin, QKeySequence::Redo);
                }
                if (search) {
                    search->setFocus();
                    ok = ok && !takes(search, QKeySequence::Undo);
                    search->insert("abc");   // typed: Ctrl+Z is the box's own until its typing is undone
                    ok = ok && takes(search, QKeySequence::Undo);
                    search->undo();
                    ok = ok && !takes(search, QKeySequence::Undo) && takes(search, QKeySequence::Redo);
                    search->clear();
                }
                check(ok, "Ctrl+Z and Ctrl+Y reach Undo and Redo from a box with nothing of its own to undo");
                // And end to end, through Qt's shortcut handling as a key press goes: Ctrl+Z with the focus in a number
                // box undoes the last build edit, Ctrl+Y brings it back.
                if (spin) {
                    w.activateWindow();
                    spin->setFocus();
                    QApplication::processEvents();
                    const QString before = box->toPlainText();
                    qt_sendShortcutOverrideEvent(spin, 0, Qt::Key_Z, Qt::ControlModifier);
                    QApplication::processEvents();
                    const QString undone = box->toPlainText();
                    qt_sendShortcutOverrideEvent(spin, 0, Qt::Key_Y, Qt::ControlModifier);
                    QApplication::processEvents();
                    check(before == "+10% Spell Damage" && undone.isEmpty() && box->toPlainText() == before,
                          "Ctrl+Z and Ctrl+Y undo and redo the build with the focus in a number box");
                }
            }
            checkTabs(w, undo, redo, check, *lines);
            box->setPlainText("+10% Spell Damage\n+5% Cast Speed");
            wait(700);
            box->setPlainText("+10% Spell Damage\n+5% Cast Speed\n+3% Attack Speed");
            wait(700);
            undo->trigger();
            undo->trigger();
            QApplication::processEvents();
            check(box->toPlainText() == "+10% Spell Damage", "two separate edits are two undo steps");

            // Config: only the names the calculation reads (alpha feedback 2), listed in the report; values show what the
            // engine uses, not "auto" (owner, 2026-11-11).
            checkConfigTab(w, check, *lines);

            // Search: the Sheet keeps matching rows and the rows above them.
            QLineEdit* sheetSearch = searchBox("Search stats");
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
            QLineEdit* lineSearch = searchBox("Search affixes");
            QTableWidget* table = lineSearch ? lineSearch->parentWidget()->findChild<QTableWidget*>() : nullptr;
            if (lineSearch && table) {
                for (QComboBox* c : lineSearch->parentWidget()->findChildren<QComboBox*>()) c->setCurrentText("All");
                const int all = table->rowCount();
                lineSearch->setText("Spell Damage");
                bool every = table->rowCount() > 0;
                for (int r = 0; r < table->rowCount(); ++r)
                    every = every && (table->item(r, 1)->text().contains("Spell Damage", Qt::CaseInsensitive) ||
                                      table->item(r, 2)->text().contains("Spell Damage", Qt::CaseInsensitive) ||
                                      table->item(r, 3)->text().contains("Spell Damage", Qt::CaseInsensitive));
                check(every && table->rowCount() < all,
                      QString("Affixes search keeps %1 of %2 affixes, all matching").arg(table->rowCount()).arg(all));
            } else {
                check(false, "the Affixes tab has a search box");
            }
            QFile out(report);
            if (out.open(QIODevice::WriteOnly | QIODevice::Text)) out.write(lines->join('\n').toUtf8() + '\n');
            QApplication::exit(0);
        });
    }
    return QApplication::exec();
}
