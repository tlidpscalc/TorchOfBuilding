// The window check's builds area: File > Open and Save as in the app's own window (BuildBrowser.h), which never shows where
// on the PC the builds are (owner, 2026-12-29: streamers), and what it does to the build files.
#include "window_check.h"

#include "BuildBrowser.h"
#include "BuildFiles.h"
#include "MainWindow.h"
#include "Preferences.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QTimer>
#include <QTreeWidget>

#include <nlohmann/json.hpp>

#include <functional>

namespace {

using windowcheck::Check;
using Kind = BuildBrowser::Place::Kind;

QByteArray textOf(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly | QIODevice::Text) ? file.readAll() : QByteArray();
}
QStringList rowsOf(const BuildBrowser& b, int column = 0) {
    QStringList rows;
    const auto* list = b.findChild<QTreeWidget*>("buildList");
    for (int i = 0; i < list->topLevelItemCount(); ++i) rows << list->topLevelItem(i)->text(column);
    return rows;
}
// Every text the window shows, tooltips too.
QString textsOf(const QWidget& w) {
    QStringList all{w.windowTitle()};
    for (const QLabel* l : w.findChildren<QLabel*>()) all << l->text() << l->toolTip();
    for (const QAbstractButton* b : w.findChildren<QAbstractButton*>()) all << b->text() << b->toolTip();
    for (const QLineEdit* e : w.findChildren<QLineEdit*>()) all << e->text() << e->placeholderText();
    for (const auto* list : w.findChildren<QTreeWidget*>())
        for (int i = 0; i < list->topLevelItemCount(); ++i)
            for (int c = 0; c < list->columnCount(); ++c) all << list->topLevelItem(i)->text(c) << list->topLevelItem(i)->toolTip(c);
    return all.join('\n');
}
// Answers the message box that the next modal call puts up; its text goes to `said`.
void answer(QMessageBox::StandardButton with, QString& said) {
    QTimer::singleShot(0, qApp, [with, &said] {
        if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            said = box->text();
            box->button(with)->click();
        }
    });
}
// Runs `use` on the browser that `open` puts up.
bool inBrowser(const std::function<void()>& open, std::function<void(BuildBrowser&)> use) {
    bool seen = false;
    QTimer::singleShot(0, qApp, [&seen, use = std::move(use)] {
        if (auto* b = qobject_cast<BuildBrowser*>(QApplication::activeModalWidget())) {
            seen = true;
            windowcheck::wait(100);   // the rows' heroes are read meanwhile
            use(*b);
            if (b->isVisible()) b->reject();
        }
    });
    open();
    return seen;
}

void checkShown(const Check& check) {
    const QString home = QDir::homePath(), user = QDir::home().dirName();
    const QString last = QString("...") + QDir::separator() + "Builds";
#ifdef Q_OS_WIN
    const QString drive = "D:/", other = "Q:/Games/Builds";
    check(buildfiles::shown("//" + user + "-pc/share/Builds") == last, "a shared folder shows only its last part");
#else
    const QString drive = "/mnt/", other = "/srv/Games/Builds";
#endif
    check(buildfiles::shown(home + "/Secret Name/Builds") == last && buildfiles::shown(drive + user + "/Builds") == last,
          "a folder that names the Windows user shows only its last part");
    check(buildfiles::shown(other) == QDir::toNativeSeparators(other), "another folder shows whole");
    bool refused = true;
    for (const char* name : {"", "a/b", "a\\b", "what?", "con", "LPT1.x", "dot.", " space"}) refused = refused && !BuildBrowser::nameProblem(name).isEmpty();
    check(refused && BuildBrowser::nameProblem("Rosa 2 (SS14) v1.5").isEmpty(), "names Windows refuses are caught");
}

#ifdef Q_OS_LINUX
// The bin of the desktop (freedesktop.org's trash), here one of the check's own: XDG_DATA_HOME names where it is.
void checkBin(const QString& root, const Check& check) {
    const QByteArray before = qgetenv("XDG_DATA_HOME");
    const QDir dir(root);
    dir.mkpath("share");   // as every home has it: Qt makes only the bin in it
    qputenv("XDG_DATA_HOME", dir.filePath("share").toUtf8());
    const QString build = dir.filePath("To delete.json");
    QFile file(build);
    if (file.open(QIODevice::WriteOnly)) file.write("{}");
    file.close();
    check(QFile::moveToTrash(build) && !QFile::exists(build) && QFile::exists(dir.filePath("share/Trash/files/To delete.json")), "a deleted build goes to the bin");
    if (before.isNull()) qunsetenv("XDG_DATA_HOME");
    else qputenv("XDG_DATA_HOME", before);
}
#endif

void checkFiles(const QString& root, const QString& build, const Check& check) {
    QStringList moved, deleted;
    BuildBrowser::Window window{.treeTitle = [](const std::string& tree) { return QString::fromStdString(tree); },
                                .moved = [&](const QString& from, const QString& to) { moved << QFileInfo(from).fileName() + ">" + QFileInfo(to).fileName(); },
                                .deleted = [&](const QString& path) { deleted << path; },
                                .trash = [](const QString& path) { return QFileInfo(path).isDir() ? QDir(path).removeRecursively() : QFile::remove(path); }};
    const QDir dir(root);
    QFile(dir.filePath("other.json")).open(QIODevice::WriteOnly);
    BuildBrowser b(BuildBrowser::Mode::Open, {{Kind::Mine, root}, {Kind::Backups, buildfiles::backupsFolder()}}, dir.filePath("Alpha.json"), window, nullptr);
    b.show();
    windowcheck::wait(100);
    check(rowsOf(b).size() == 2 && rowsOf(b, 1).contains("Not a build") && rowsOf(b, 2).contains("97"), "builds are listed with hero and level: " + rowsOf(b, 1).join(", "));

    check(b.makeFolder("Rosa") && dir.exists("Rosa") && rowsOf(b).first() == "Rosa", "a new folder is made, on top of the list");
    // Its backups go where the build goes.
    buildfiles::backUp(dir.filePath("Alpha.json"), "newer", 5);
    check(b.rename(dir.filePath("Alpha.json"), "Beta.json") && dir.exists("Beta.json") && !dir.exists("Alpha.json"), "a build is renamed");
    check(b.moveTo(dir.filePath("Beta.json"), dir.filePath("Rosa")) && textOf(dir.filePath("Rosa/Beta.json")) == build.toUtf8(), "and moved into a folder");
    check(b.rename(dir.filePath("Rosa"), "Rosa 2") && dir.exists("Rosa 2/Beta.json") && moved == QStringList({"Alpha.json>Beta.json", "Beta.json>Beta.json", "Rosa>Rosa 2"}),
          "the folder renamed with it");
    check(QDir(buildfiles::backupsFolderOf(dir.filePath("Rosa 2/Beta.json"))).entryList({"*.json"}).size() == 1, "its backups follow");

    QString said;
    answer(QMessageBox::Ok, said);
    check(!b.rename(dir.filePath("other.json"), "a:b") && said.contains("cannot have") && dir.exists("other.json"), "a bad name is refused: " + said);
    check(b.makeCopy(dir.filePath("other.json")) && b.makeCopy(dir.filePath("other.json")) && dir.exists("other (copy).json") && dir.exists("other (copy 2).json"),
          "copies get names of their own");
    said.clear();
    answer(QMessageBox::Ok, said);
#ifdef Q_OS_WIN
    const QString taken = "Other (Copy)";
#else
    const QString taken = "other (copy)";   // another case is another name there
#endif
    check(!b.rename(dir.filePath("other.json"), taken) && said.contains("already") && dir.exists("other.json"), "no build is renamed over another");

    auto* search = b.findChild<QLineEdit*>("buildSearch");
    search->setText("beta");
    check(rowsOf(b) == QStringList{"Rosa 2 / Beta"}, "the search looks in the folders too: " + rowsOf(b).join(", "));
    search->clear();
    b.showPlace(Kind::Backups);
    check(rowsOf(b).contains("Beta") && !b.remove(buildfiles::backupsFolderOf(dir.filePath("Rosa 2/Beta.json"))), "backups are listed by build, and cannot be changed");
    b.showPlace(Kind::Mine);
    check(b.remove(dir.filePath("other.json")) && !dir.exists("other.json") && deleted.size() == 1, "a build is deleted");
    b.close();
}

void checkWindow(MainWindow& w, const QString& root, const Check& check) {
    const QString user = QDir::home().dirName();
    const QString shot = qEnvironmentVariable("TOB_BUILDS_SHOT");   // Dev: a folder for pictures of both windows
    QString texts;
    auto grab = [&](BuildBrowser& b, const char* name) {
        texts += textsOf(b);
        if (!shot.isEmpty()) b.grab().save(QDir(shot).filePath(name));
    };
    auto press = [](BuildBrowser& b, const char* name) { b.findChild<QPushButton*>(name)->click(); };

    // Save as: into a folder, under a new name; the open build is that file then.
    QAction* saveAs = windowcheck::action(w, "Save as...");
    QAction* open = windowcheck::action(w, "Open...");
    check(saveAs && open, "File has Open and Save as");
    if (!saveAs || !open) return;
    const bool saving = inBrowser([&] { saveAs->trigger(); }, [&](BuildBrowser& b) {
        check(b.findChild<QLineEdit*>("buildName")->text() == "Mia_Sage_2", "Save as offers the build's name");
        b.showFolder(root + "/Rosa 2");
        b.setName("Saved here");
        grab(b, "save.png");
        press(b, "buildOk");
    });
    check(saving && QFile::exists(root + "/Rosa 2/Saved here.json") && w.windowTitle().startsWith("Saved here.json -"), "Save as writes it there");

    // Renamed while it is open: Save writes to the new name.
    const bool browsed = inBrowser([&] { open->trigger(); }, [&](BuildBrowser& b) {
        check(b.select(root + "/Rosa 2/Saved here.json"), "Open starts in the open build's folder");
        grab(b, "open.png");
        b.rename(root + "/Rosa 2", "Rosa 3");
        b.showFolder(root);
        grab(b, "folders.png");
        b.showPlace(Kind::Backups);
        grab(b, "backups.png");
        b.showPlace(Kind::Examples);
        windowcheck::wait(300);
        check(rowsOf(b).contains("Mia_Sage_2") && !rowsOf(b, 1).contains(QString()), "the example builds are listed, each with its hero");
        grab(b, "examples.png");
    });
    check(browsed && QSettings().value("recentBuilds").toStringList().first().endsWith("/Rosa 3/Saved here.json"), "Recent follows a renamed folder");
    windowcheck::action(w, "Save")->trigger();
    check(QFile::exists(root + "/Rosa 3/Saved here.json") && !QDir(root + "/Rosa 2").exists(), "Save writes to the renamed place");
    check(!user.isEmpty() && !texts.contains(user, Qt::CaseInsensitive) && !texts.contains(":/") && !texts.contains(":\\"), "no window shows where on the PC the builds are");

    // A build whose skill was renamed since: opened under its name now, and saved with the ids of its names.
    nlohmann::json saved = nlohmann::json::parse(textOf(root + "/Rosa 3/Saved here.json").toStdString());
    const nlohmann::json ids = saved.value("name_ids", nlohmann::json::object());
    const std::string main = saved["skills"].value("main", "");
    check(ids.contains("skills") && ids["skills"].contains(main), "Save writes the ids of the build's names");
    check(saved.value("season", "").starts_with("SS"), "Save writes the season of the game data");
    std::string text = saved.dump();
    for (std::size_t at = 0; (at = text.find('"' + main + '"', at)) != std::string::npos; at += 10) text.replace(at, main.size() + 2, "\"Old Name\"");
    QFile renamed(root + "/Renamed.json");
    if (renamed.open(QIODevice::WriteOnly)) renamed.write(QByteArray::fromStdString(text));
    renamed.close();
    const bool openedOld = inBrowser([&] { open->trigger(); }, [&](BuildBrowser& b) {
        b.showFolder(root);
        b.select(root + "/Renamed.json");
        press(b, "buildOk");
    });
    windowcheck::wait(100);
    const QString said = w.statusBar()->currentMessage();
    windowcheck::action(w, "Save")->trigger();
    check(openedOld && said.contains("Old Name") && said.contains(QString::fromStdString(main)), "opening a build with a renamed skill says so");
    check(nlohmann::json::parse(textOf(root + "/Renamed.json").toStdString()) == saved, "and the build has the name of today");

    // Back to the build the area started on, through Open.
    const QString example = QDir::current().absoluteFilePath("data/builds/Mia_Sage_2.json");
    QFile::copy(example, root + "/Mia_Sage_2.json");
    const bool opened = inBrowser([&] { open->trigger(); }, [&](BuildBrowser& b) {
        b.showFolder(root);
        b.select(root + "/Mia_Sage_2.json");
        press(b, "buildOk");
    });
    check(opened && w.windowTitle().startsWith("Mia_Sage_2.json -"), "Open opens the build picked");
}

}  // namespace

void windowcheck::builds(Run& run) {
    const QString root = QDir(prefs::dataFolder()).filePath("my builds");
    QDir().mkpath(root);
    QFile::copy("data/builds/Mia_Sage_2.json", root + "/Alpha.json");
    checkShown(run.check);
    checkFiles(root, QString::fromUtf8(textOf(root + "/Alpha.json")), run.check);
#ifdef Q_OS_LINUX
    checkBin(prefs::dataFolder(), run.check);
#endif
    const QString before = prefs::buildsFolder();
    prefs::setBuildsFolder(root);
    checkWindow(run.w, root, run.check);
    prefs::setBuildsFolder(before);
    run.box->setPlainText(kEdit);
    wait(500);
    while (run.w.recalculationWaits()) QApplication::processEvents(QEventLoop::AllEvents, 20);
}
