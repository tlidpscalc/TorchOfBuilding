#pragma once

#include <functional>

#include <QString>

class QObject;
class QWidget;

// Updates from the GitHub releases (tools/release/publish.ps1 makes them): a check on start and every hour while the
// app is open (can be switched off; a new version shows as a button at the right of the menu bar, and once a day on start as
// the dialog) and Help -> Check for updates. "Update now" downloads the release's zip, checks it against the
// .sha256 published with it, unpacks it, and hands over to a small script (.cmd, on Linux .sh) that waits for the app to
// close, puts the new files over the old ones (files the player made stay) and starts it again. Only a packaged copy in a
// folder it may write updates itself (data/package.json, written by package.ps1); elsewhere the release page opens instead.
// TOB_UPDATE_URL replaces the GitHub releases address (the window check's stand-in server).
namespace updater {

// Semantic-version order: "0.10.0-alpha" > "0.9.3-alpha", "0.1.0-alpha.14" > "0.1.0-alpha.9", "1.0.0" > "1.0.0-beta".
// -1, 0 or 1; a leading "v" is ignored.
int compareVersions(const QString& a, const QString& b);

QString currentVersion();
bool isPackaged();   // this copy came from a release zip (and so may update itself)
QString installDir();
// The release file this copy is replaced by: the Windows zip, or on Linux the app's own package (never the
// -linux-x64.zip, which holds only the command-line tob_coverage). A release without it is not offered.
QString packageName(const QString& version);
QString programName();   // the app's file in that package: TorchOfBuilding.exe, on Linux TorchOfBuilding

struct Release {
    QString version, notes, page;   // "0.11.0-alpha", the release text (Markdown), its GitHub page
    QString zipUrl, sha256Url;      // the package and its checksum file
    qint64 zipSize = 0;
};

// The newest release newer than this copy (drafts left out; pre-releases count, as every alpha is one), or none.
using Found = std::function<void(bool ok, const Release* newer, const QString& error)>;
void check(QObject* context, Found found);

// Downloads, verifies and unpacks `release` into a fresh folder, then writes the hand-over script for `install`. The folder is
// a temporary one; on Linux ".update" in `install`, as /tmp is often kept in memory and files on the same disk can be moved.
// `done` gets the script's path, or the reason it failed (the folder is gone then). The caller starts the script and quits.
// Deleting `context` stops the download.
using Prepared = std::function<void(bool ok, const QString& script, const QString& error)>;
void prepare(QObject* context, const Release& release, const QString& install, Prepared done,
             std::function<void(qint64 got, qint64 total)> progress = {});

// The hand-over script: waits for process `pid` running `image` (its exe's file name) to end, puts `from` over `install`
// (copied; moved on Linux), starts the app there if it has one, and leaves a log next to itself. Both the id and the name
// are matched: a process id is used again once it is free.
QString writeSwapScript(const QString& from, const QString& install, qint64 pid, const QString& image);

// Settings: the checks the app makes by itself, and a version the player chose to skip.
bool checkOnStart();
void setCheckOnStart(bool on);

// What the window gives: `closeForUpdate` closes the app once "Update now" has the update ready (true: the hand-over
// starts), or keeps it open (false) and nothing happens. `notice` is told the newer version to show on the menu bar, or
// null for none: nothing newer, or one the player skipped.
struct Window {
    std::function<bool()> closeForUpdate;
    std::function<void(const Release* newer)> notice;
};

// Start: the dialog too, but at most once a day; Background: only the notice; neither for a skipped version or with the
// setting off. Manual (Help -> Check for updates): the dialog, or that there is nothing new, or what went wrong.
enum class Asked { Start, Background, Manual };
void run(QWidget* window, Asked asked, const Window& on);

// The dialog with the release's notes: update, skip or later. One that is open already is brought to the front.
void show(QWidget* window, const Release& release, const Window& on);

} // namespace updater
