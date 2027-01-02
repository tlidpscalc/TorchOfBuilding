#pragma once
// App settings that belong to no one page (owner, 2026-12-24): how the app starts, its size on screen, where builds are
// kept and backed up, the autosave, the game log watch and what the Dummy tab starts with. Settings (SettingsDialog.h)
// shows them; each is read from QSettings when asked and has its default here.
#include <QString>

class QWidget;

namespace prefs {

// The app's data folder (the autosave, backups), or TOB_SETTINGS_DIR for dev runs and the window check.
QString dataFolder();

// Interface size, in % on top of Windows' own scaling. Qt takes it only at the start (applyScale, before QApplication
// exists), so a new one waits for a restart: runningScale() is the size this run has.
inline constexpr int kScales[] = {90, 100, 110, 125, 140, 150};
int scale();
void setScale(int percent);
int runningScale();
void applyScale();
// Numbers in game text are read with a decimal point whatever the computer's language (after QApplication exists: on Linux it
// takes the language's own rules, and std::stod then read "1.4" as 1 where the decimal sign is a comma).
void readDecimalPoints();
// With a bigger interface, windows opening larger than the screen are cut to it (after QApplication exists).
void fitWindowsToScreen();

// The main window's size and place: maximized the first time, then as it was left (owner, 2026-12-24).
void placeWindow(QWidget& window);
void keepWindow(const QWidget& window);

bool reopenLast();   // start on the last build opened or saved (default: a fresh new one)
void setReopenLast(bool on);

QString buildsFolder();   // the player's own, empty for the usual one (MainWindow::buildsFolder)
void setBuildsFolder(const QString& folder);

inline constexpr int kMaxBackups = 100;
int backups();   // versions kept of each build file when Save replaces it (BuildFiles.h); 0: none
void setBackups(int count);

int autosaveSeconds();
void setAutosaveSeconds(int seconds);

bool watchGameLog();   // read price checks from the game's log while the app is open
void setWatchGameLog(bool on);

bool keywordHint();   // the note under a hover card that Ctrl reaches its keywords; off once the player did it (Keywords.h)
void setKeywordHint(bool on);

inline constexpr int kMaxPactLevel = 6;
int pactLevel();   // the level a Pactspirit newly put on a portrait starts at (owner, 2026-12-31): 1 to 6, 6 by default
void setPactLevel(int level);

bool convertItems();   // Convert gives gear, memories and the like the new season's numbers too; as last ticked, on at first
void setConvertItems(bool on);
bool captureHovers();   // hover cards also drawn inside the window, for OBS's Window Capture (CaptureCopies.h); off by default
void setCaptureHovers(bool on);

// How much of the processor Find upgrades takes (owner, 2026-12-26): light, the default, a quarter of its threads (1 to 8);
// else three quarters (2 to 16).
bool lightUpgrades();
void setLightUpgrades(bool on);
int upgradeThreads(int processorThreads, bool light);

// What the Dummy tab and the Advanced Dummy start with.
struct Dummy {
    int seconds = 60;
    bool instant = false;
    int speed = 1;
    int runs = 200;
    bool cap = false;
};
inline constexpr int kDummySpeeds[] = {1, 2, 5, 10, 20};
Dummy dummy();
void setDummy(const Dummy& d);

void reset();   // all of the above but the window's place back to their defaults

}  // namespace prefs
