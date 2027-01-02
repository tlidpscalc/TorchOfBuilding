#pragma once
// The window check: drives the real window and writes ok/FAIL lines to a report, in areas (2026-12-22) with one file each
// (window_check_<area>.cpp), so an edit compiles its area alone and an area can be run on its own. tools\window_check.ps1
// builds it and runs the areas named, or all of them side by side; by hand, offscreen:
//   TOB_UITEST=<report file>    turns it on; with TOB_SETTINGS_DIR=<empty folder> and a short TOB_AUTOSAVE_MS (400)
//   TOB_UITEST_AREAS=<a>[,<b>]  only these areas ("-<a>": all but it); not set, all of them
// or, instead of the areas, one of the runs that need a start of their own: TOB_UITEST_FRESH, TOB_UITEST_RECOVER,
// TOB_UITEST_THEMES, TOB_UITEST_REOPEN, TOB_UITEST_RESTART, TOB_UITEST_SEASON, TOB_UITEST_CONFIG_EXIT, TOB_UITEST_LANGUAGE (each described where it is written). The exit code is 1 on a FAIL line.
//
// An area needs nothing from another: each starts on Mia_Sage_2 as opened, on its Summary tab, with one unsaved edit
// (kEdit in the Custom modifiers), and must leave the build so. A new check goes in its area's file as a function of its
// own; a new area is declared here and named in kAreas (window_check.cpp).
#include <functional>

#include <QString>
#include <QStringList>

class MainWindow;
class QAction;
class QAbstractButton;
class QLineEdit;
class QPlainTextEdit;
class QWidget;

// Starts the window check when TOB_UITEST is set; it runs in the app's event loop and ends the app.
void startWindowCheck(MainWindow& w);

namespace windowcheck {

using Check = std::function<void(bool, const QString&)>;

inline constexpr const char* kEdit = "+10% Spell Damage";   // the edit each area starts with

struct Run {
    MainWindow& w;
    QAction* undo;
    QAction* redo;
    QPlainTextEdit* box;   // Custom modifiers
    const Check& check;
    QStringList& lines;    // notes for the report ("     ...")
};

void wait(int ms);   // with events handled
QAction* action(const MainWindow& w, const QString& text);
// A control of the Settings window by its object name (the window is made for it, and left closed).
QAbstractButton* setting(const QWidget& w, const QString& name);
QLineEdit* searchBox(const MainWindow& w, const QString& hintStart);

// The areas.
void undo(Run& run);
void reload(Run& run);
void reload2(Run& run);
void summary(Run& run);
void dummy(Run& run);
void loadouts(Run& run);
void versions(Run& run);
void notes(Run& run);
void gameImport(Run& run);   // "import" (a keyword in C++20)
void netherrealm(Run& run);
void themes(Run& run);
void config(Run& run);
void results(Run& run);
void upgrades(Run& run);
void autodps(Run& run);
void settings(Run& run);
void builds(Run& run);
void wording(Run& run);
void controls(Run& run);
void keywordCards(Run& run);   // "keywords" (the namespace's name)

// The runs with a start of their own.
void freshStart(MainWindow& w, const Check& check, QStringList& lines);
void recovery(MainWindow& w, const Check& check, QStringList& lines);
void themeSwitches(MainWindow& w, const Check& check, QStringList& lines);
void reopenStart(MainWindow& w, const Check& check, QStringList& lines);
void restart(MainWindow& w, const Check& check, QStringList& lines);
void season(MainWindow& w, const Check& check, QStringList& lines);
void crashes(MainWindow& w, const Check& check, QStringList& lines);
void configExit(MainWindow& w, const Check& check, QStringList& lines);
void language(MainWindow& w, const Check& check, QStringList& lines);
void languageTabs(MainWindow& w, const Check& check, QStringList& lines);      // its second part
void languageResults(MainWindow& w, const Check& check, QStringList& lines);   // and its third

} // namespace windowcheck
