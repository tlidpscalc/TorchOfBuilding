// The window check's start, its list of areas and what they share (window_check.h).
#include "window_check.h"

#include "FeedbackCheck.h"
#include "MainWindow.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QElapsedTimer>
#include <QDialog>
#include <QEventLoop>
#include <QFile>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSettings>
#include <QTimer>

#include <algorithm>
#include <vector>

namespace windowcheck {

void wait(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

QAction* action(const MainWindow& w, const QString& text) {
    for (QAction* a : w.findChildren<QAction*>())
        if (a->text() == text) return a;
    return nullptr;
}

QAbstractButton* setting(const QWidget& w, const QString& name) {
    auto* dialog = w.findChild<QDialog*>("settingsDialog");
    if (!dialog)
        if (auto* open = w.findChild<QAction*>("openSettings")) {
            open->trigger();
            dialog = w.findChild<QDialog*>("settingsDialog");
            if (dialog) dialog->close();
        }
    return dialog ? dialog->findChild<QAbstractButton*>(name) : nullptr;
}

QLineEdit* searchBox(const MainWindow& w, const QString& hintStart) {
    for (QLineEdit* e : w.findChildren<QLineEdit*>())
        if (e->placeholderText().startsWith(hintStart)) return e;
    return nullptr;
}

namespace {

struct Area {
    const char* name;
    void (*run)(Run&);
};
// Run in this order. The stand-in servers of "feedback" are asked for by its environment variables (FeedbackCheck.cpp).
constexpr Area kAreas[] = {
    {"undo", undo},
    {"reload", reload},
    {"reload2", reload2},
    {"summary", summary},
    {"dummy", dummy},
    {"loadouts", loadouts},
    {"versions", versions},
    {"notes", notes},
    {"feedback", [](Run& run) { checkFeedback(run.w, run.check, run.lines); }},
    {"updates", [](Run& run) { checkUpdates(run.w, run.check, run.lines); }},
    {"import", gameImport},
    {"netherrealm", netherrealm},
    {"themes", themes},
    {"config", config},
    {"results", results},
    {"autodps", autodps},
    {"settings", settings},
    {"builds", builds},
    {"wording", wording},
    {"upgrades", upgrades},
    {"keywords", keywordCards},
    {"controls", controls},
};

// The areas TOB_UITEST_AREAS names, or all but the ones it names with a "-"; not set, all of them. A name that is no area
// fails: it would check nothing.
std::vector<Area> areasToRun(const Check& check) {
    QStringList only, but;
    for (const QString& part : qEnvironmentVariable("TOB_UITEST_AREAS").split(',', Qt::SkipEmptyParts)) {
        const bool out = part.startsWith('-');
        const QString name = out ? part.mid(1) : part;
        (out ? but : only) << name;
        if (std::none_of(std::begin(kAreas), std::end(kAreas), [&](const Area& a) { return name == a.name; })) {
            QStringList names;
            for (const Area& a : kAreas) names << a.name;
            check(false, "no area \"" + name + "\"; the areas are: " + names.join(' '));
            return {};
        }
    }
    std::vector<Area> run;
    for (const Area& a : kAreas)
        if ((only.isEmpty() || only.contains(a.name)) && !but.contains(a.name)) run.push_back(a);
    return run;
}

void runAreas(MainWindow& w, const Check& check, QStringList& lines) {
    const std::vector<Area> areas = areasToRun(check);
    if (areas.empty()) return;
    Run run{w, action(w, "Undo"), action(w, "Redo"), w.findChild<QPlainTextEdit*>("extraLines"), check, lines};
    check(run.undo && run.redo && run.box, "Undo, Redo and the Custom modifiers box exist");
    if (!run.undo || !run.redo || !run.box) return;
    check(!run.undo->isEnabled() && !w.windowTitle().contains('*'), "a freshly opened build has nothing to undo");
    const QStringList recent = QSettings().value("recentBuilds").toStringList();
    check(!recent.isEmpty() && recent.first().endsWith("Mia_Sage_2.json"), "the opened build is first in Recent");
    run.box->setPlainText(kEdit);
    for (const Area& a : areas) {
        while (w.recalculationWaits()) QApplication::processEvents(QEventLoop::AllEvents, 20);
        QElapsedTimer clock;
        clock.start();
        a.run(run);
        lines << QString("== %1: %2 s").arg(a.name).arg(clock.elapsed() / 1000.0, 0, 'f', 1);
        // Left otherwise, the next area would start on another build than it does when run alone.
        if (run.box->toPlainText() != kEdit || !w.windowTitle().contains('*')) check(false, QString(a.name) + " leaves the build as it found it");
    }
}

} // namespace

} // namespace windowcheck

// The part of the language run asked for (window_check_language.cpp).
auto languageRun() {
    const QString part = qEnvironmentVariable("TOB_UITEST_LANGUAGE");
    return part == "tabs" || part == "slates" || part == "follower" ? windowcheck::languageTabs
           : part == "results"                                      ? windowcheck::languageResults
                                                                    : windowcheck::language;
}

void startWindowCheck(MainWindow& w) {
    using namespace windowcheck;
    const QString report = qEnvironmentVariable("TOB_UITEST");
    if (report.isEmpty()) return;
    auto set = [](const char* name) { return qEnvironmentVariableIsSet(name); };
    const auto run = set("TOB_UITEST_RECOVER")       ? recovery
                     : set("TOB_UITEST_THEMES")      ? themeSwitches
                     : set("TOB_UITEST_CONFIG_EXIT") ? configExit
                     : set("TOB_UITEST_LANGUAGE")    ? languageRun()
                     : set("TOB_UITEST_REOPEN")      ? reopenStart
                     : set("TOB_UITEST_RESTART")     ? restart
                     : set("TOB_UITEST_SEASON")      ? season
                     : set("TOB_UITEST_CRASH")       ? crashes
                     : set("TOB_UITEST_FRESH")       ? freshStart
                                                     : runAreas;
    QTimer::singleShot(1500, &w, [&w, report, run] {
        QStringList lines;
        bool failed = false;
        const Check check = [&](bool ok, const QString& what) {
            lines << QString(ok ? "ok   " : "FAIL ") + what;
            failed = failed || !ok;
        };
        run(w, check, lines);
        if (lines.isEmpty()) return;   // the start that restarts itself: the next one reports
        QFile out(report);
        if (out.open(QIODevice::WriteOnly | QIODevice::Text)) out.write(lines.join('\n').toUtf8() + '\n');
        QApplication::exit(failed ? 1 : 0);
    });
}
