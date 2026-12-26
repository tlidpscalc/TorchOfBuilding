// The window check's config area: the Config tab with its background passes, Custom modifiers' Parsed lines and the
// Position box; and the "exit" run, which closes the window on a build whose passes are still going.
#include "window_check.h"

#include "ConfigPage.h"
#include "MainWindow.h"
#include "PositionBox.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEnterEvent>
#include <QEventLoop>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QTabWidget>
#include <QToolButton>

#include <cmath>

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
    const auto distant = [box](bool yes) {   // "Distant (6 m or more): yes" (owner, 2026-12-26)
        const QString want = PositionBox::tr("Distant") + "</span>", answer = "<b>" + (yes ? PositionBox::tr("yes") : PositionBox::tr("no")) + "</b>";
        return std::ranges::any_of(box->findChildren<QLabel*>(), [&](const QLabel* l) {
            const qsizetype i = l->text().indexOf(want);
            return i >= 0 && l->text().mid(i).contains(answer);
        });
    };
    check(distant(true), "7.6 m from the dummy reads as Distant");
    if (!dir.isEmpty()) box->grab().save(QDir(dir).filePath("position_set.png"));
    if (auto* reset = box->findChild<QToolButton*>("reset")) reset->click();
    wait(500);
    check(std::abs(map->position().metres - before.metres) < 0.01, "the Position box's reset goes back to the assumed distance");
    check(distant(false), "the assumed distance does not read as Distant");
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
    QTabWidget* tabs = w.findChild<QTabWidget*>("editTabs");   // the rows are made as the tab opens
    const int before = tabs ? tabs->currentIndex() : -1;
    if (tabs) tabs->setCurrentIndex(tabs->indexOf(page));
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
    if (tabs) tabs->setCurrentIndex(before);
}

// Report 59: with "Loses Fervor at Low Life" at Low Life the Fervor row stays listed and says why it does nothing; a
// fixed Fervor Rating keeps it (owner, 2026-11-02), and so does Low Life off.
static void checkFervorNote(windowcheck::Run& run) {
    auto* page = run.w.findChild<ConfigPage*>();
    auto* tabs = run.w.findChild<QTabWidget*>("editTabs");
    if (!page || !tabs) return run.check(false, "the Config tab exists");
    const int before = tabs->currentIndex();
    tabs->setCurrentIndex(tabs->indexOf(page));
    auto settle = [page] {
        windowcheck::wait(700);   // the edit's recalculation starts the pass
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 20000 && page->relevanceBusy()) QApplication::processEvents(QEventLoop::AllEvents, 50);
    };
    auto row = [page](const std::string& name) -> ConfigRow* {
        for (ConfigRow* r : page->findChildren<ConfigRow*>())
            if (r->name() == name && !r->isHidden()) return r;
        return nullptr;
    };
    auto note = [&row] { return row("fervor") ? row("fervor")->note() : QString("no row"); };
    const QString text = run.box->toPlainText();
    const QString loses = text + "\nHave Fervor\nLoses Fervor at Low Life";
    run.box->setPlainText(loses);
    settle();
    const QString fullLife = note();
    auto* showAll = page->findChild<QPushButton*>("showAll");
    if (showAll) showAll->setChecked(true);
    if (ConfigRow* low = row("low life"))
        for (QPushButton* b : low->findChildren<QPushButton*>())
            if (b->text() == "On") b->click();
    if (showAll) showAll->setChecked(false);
    settle();
    run.check(!fullLife.contains("Low Life") && note().contains("Loses Fervor at Low Life") && row("low life"),
              "Config's Fervor row says Fervor is lost at Low Life, beside the Low Life switch (" + note() + ")");
    if (const QString dir = qEnvironmentVariable("TOB_UITEST_CONFIG_SHOT"); !dir.isEmpty()) run.w.grab().save(QDir(dir).filePath("config_fervor.png"));
    run.box->setPlainText(loses + "\nHas 130 point(s) of fixed Fervor Rating");
    settle();
    run.check(!note().contains("Low Life"), "a fixed Fervor Rating keeps Fervor at Low Life: no note");
    for (int i = 0; i < 3; ++i) {
        run.undo->trigger();
        settle();
    }
    run.check(run.box->toPlainText() == text, "Undo takes the Fervor steps back");
    tabs->setCurrentIndex(before);
}

// Eternity (owner, 2026-12-26): every Eternal buff its lines give is listed, those that change no DPS too, capped at the roll.
static void checkEternity(windowcheck::Run& run) {
    auto* page = run.w.findChild<ConfigPage*>();
    auto* tabs = run.w.findChild<QTabWidget*>("editTabs");
    if (!page || !tabs) return run.check(false, "the Config tab exists");
    const int before = tabs->currentIndex();
    tabs->setCurrentIndex(tabs->indexOf(page));
    auto settle = [page] {
        windowcheck::wait(700);
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 20000 && page->relevanceBusy()) QApplication::processEvents(QEventLoop::AllEvents, 50);
    };
    auto row = [page](const std::string& name) -> ConfigRow* {
        for (ConfigRow* r : page->findChildren<ConfigRow*>())
            if (r->name() == name && !r->isHidden()) return r;
        return nullptr;
    };
    auto type = [&](const std::string& name, const QString& text) {
        ConfigRow* r = row(name);
        auto* edit = r ? r->findChild<QLineEdit*>() : nullptr;
        if (!edit) return;
        edit->setText(text);
        emit edit->editingFinished();
        settle();
    };
    const QString text = run.box->toPlainText();
    const QStringList kNames{"morale", "nightmare", "shadow", "guard", "reign"};
    run.check(!row("eternal morale stacks") && !row("eternal guard stacks"), "no Eternal buffs without Eternity");
    QString worn = text;
    for (int i = 0; i < 4; ++i)
        worn += QString("\n+50% chance to gain 1 stack(s) of Eternal %1 on defeat. Stacks up to %2 time(s)").arg(kNames[i]).arg(156 + i);
    run.box->setPlainText(worn + "\n+50% chance to gain 1 stack(s) of Eternal Reign upon defeating an Elite, up to 10 stacks");
    settle();
    bool all = true;
    for (int i = 0; i < 5; ++i) {
        ConfigRow* r = row("eternal " + kNames[i].toStdString() + " stacks");
        all = all && r && r->value() == 0.0 && r->entry().max == (i < 4 ? 156.0 + i : 10.0) && !r->note().isEmpty();
    }
    run.check(all, "Config lists all five Eternal buffs at 0, each with its line's roll as the cap");
    if (const QString dir = qEnvironmentVariable("TOB_UITEST_CONFIG_SHOT"); !dir.isEmpty()) run.w.grab().save(QDir(dir).filePath("config_eternity.png"));
    type("eternal morale stacks", "999");
    ConfigRow* morale = row("eternal morale stacks");
    run.check(morale && morale->value() == 156.0, "999 stacks become the roll's 156");
    for (QToolButton* b : morale ? morale->findChildren<QToolButton*>("step") : QList<QToolButton*>{})
        if (b->text() == "+") b->click();
    settle();
    morale = row("eternal morale stacks");
    run.check(morale && morale->value() == 156.0, "and + stays there");
    for (int i = 0; i < 6 && run.box->toPlainText() != text; ++i) {
        run.undo->trigger();
        settle();
    }
    run.check(run.box->toPlainText() == text && !row("eternal guard stacks"), "Undo takes the Eternal buffs away");
    tabs->setCurrentIndex(before);
}

void windowcheck::config(Run& run) {
    checkConfigTab(run.w, run.check, run.lines);
    checkFervorNote(run);
    checkEternity(run);
}

// TOB_UITEST_CONFIG_EXIT (with a build named by TOB_OPEN, issue #3): the Config steps on that build, then the window
// closes at once, its passes still running; the process must exit cleanly (exit code 0). A Mobility build with long
// passes (Bmlego_gale2) crashed every time before ~MainWindow deleted the pages first.
void windowcheck::configExit(MainWindow& w, const Check& check, QStringList& lines) { checkConfigMobility(w, check, lines); }
