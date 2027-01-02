// The window check's updater part: version order, a stand-in GitHub serving a release (its list, zip and checksum),
// the download and unpacking, the hand-over script on a scratch folder, and the build reopened where it was.
#include "window_check.h"
#include "FeedbackCheck.h"
#include "MainWindow.h"
#include "Updater.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QTabWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QToolBar>
#include <QToolButton>

#include <map>

#include <nlohmann/json.hpp>

namespace {

// GETs only: each path answers with fixed bytes. `stalled`: that path stops half way and never ends.
struct Files : QTcpServer {
    std::map<QString, QByteArray> files;
    QString stalled;
    bool stalling = false;
    Files() {
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket* socket = nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                    const QByteArray head = socket->readAll();
                    const QString path = QString::fromLatin1(head.split(' ').value(1));
                    const auto it = files.find(path);
                    const QByteArray body = it == files.end() ? QByteArray("not found") : it->second;
                    socket->write((it == files.end() ? "HTTP/1.1 404 Not Found" : "HTTP/1.1 200 OK") +
                                  QByteArray("\r\nConnection: close\r\nContent-Length: ") + QByteArray::number(body.size()) +
                                  "\r\n\r\n" + (path == stalled ? body.left(body.size() / 2) : body));
                    if (path == stalled) return void(stalling = true);
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }
};

bool waitUntil(const std::function<bool()>& done, int ms) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < ms) QApplication::processEvents(QEventLoop::AllEvents, 20);
    return done();
}

void writeFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write(bytes);
}

QByteArray readFile(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

int runCmd(const QString& program, const QStringList& args, int ms = 60000) {
    QProcess p;
    p.start(program, args);
    if (!p.waitForFinished(ms)) return -1;
    return p.exitCode();
}

#ifdef Q_OS_WIN
QString tarExe() { return QDir(qEnvironmentVariable("SystemRoot", "C:\\Windows")).filePath("System32/tar.exe"); }
#else
QString tarExe() { return "tar"; }
#endif

void checkVersions(const std::function<void(bool, const QString&)>& check) {
    using updater::compareVersions;
    check(compareVersions("0.10.0-alpha", "0.9.3-alpha") > 0 && compareVersions("v0.10.0-alpha", "0.10.0-alpha") == 0 &&
              compareVersions("0.1.0-alpha.14", "0.1.0-alpha.9") > 0 && compareVersions("1.0.0", "1.0.0-beta") > 0 &&
              compareVersions("1.0.0-alpha", "1.0.0-beta") < 0 && compareVersions("0.10.1-alpha", "0.10.0") > 0,
          "versions order as releases do (0.10.0 after 0.9.3, alpha.14 after alpha.9, a release after its betas)");
}

// The download through the stand-in: the newest release found, fetched, checked and unpacked, the script written.
void checkDownload(QWidget& w, const std::function<void(bool, const QString&)>& check, const QString& scratch) {
    // A package as package.ps1 zips it, or the Linux workflow packs it: one folder with the program and data.
    const QString pkg = QDir(scratch).filePath("pkg/TorchOfBuilding-99.0.0");
    writeFile(pkg + "/" + updater::programName(), "new exe");
    writeFile(pkg + "/data/new.txt", "new");
#ifdef Q_OS_WIN
    const QString zip = QDir(scratch).filePath("pkg.zip");
#else
    const QString zip = QDir(scratch).filePath("pkg.tar.gz");
#endif
    runCmd(tarExe(), {"-a", "-c", "-f", QDir::toNativeSeparators(zip), "-C", QDir::toNativeSeparators(QDir(scratch).filePath("pkg")),
                      "TorchOfBuilding-99.0.0"});
    const QByteArray bytes = readFile(zip);
    check(!bytes.isEmpty(), "the stand-in package is zipped");

    Files server;
    server.listen(QHostAddress::LocalHost);
    const QString base = QString("http://127.0.0.1:%1").arg(server.serverPort());
    auto release = [&](const char* tag, bool draft, bool withSum) {
        nlohmann::json assets = nlohmann::json::array({{{"name", updater::packageName(tag + 1).toStdString()},
                                                        {"browser_download_url", (base + "/zip").toStdString()},
                                                        {"size", bytes.size()}}});
        if (withSum)
            assets.push_back({{"name", updater::packageName(tag + 1).toStdString() + ".sha256"},
                              {"browser_download_url", (base + "/sha").toStdString()}});
        return nlohmann::json{{"tag_name", tag}, {"draft", draft}, {"body", "## New\n- things"},
                              {"html_url", "https://example.invalid/release"}, {"assets", assets}};
    };
    // A draft (never offered), a newer one with no checksum (skipped), an older one, and the one to take.
    const nlohmann::json list = {release("v100.0.0", true, true), release("v101.0.0", false, false),
                                 release("v0.0.1", false, true), release("v99.0.0", false, true)};
    server.files["/releases?per_page=20"] = QByteArray::fromStdString(list.dump());
    server.files["/zip"] = bytes;
    server.files["/sha"] = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() + "  pkg.zip\n";
    qputenv("TOB_UPDATE_URL", base.toUtf8());

    bool answered = false;
    std::optional<updater::Release> found;
    updater::check(&w, [&](bool ok, const updater::Release* newer, const QString&) {
        answered = ok;
        if (newer) found = *newer;
    });
    waitUntil([&] { return answered; }, 10000);
    check(found && found->version == "99.0.0" && found->zipUrl == base + "/zip" && found->notes.contains("things"),
          "the check finds the newest published release with a checksum, past drafts");
    if (!found) return;

    const QString install = QDir(scratch).filePath("install");
    QDir().mkpath(install);
    bool done = false, ok = false;
    QString script;
    updater::prepare(&w, *found, install, [&](bool good, const QString& s, const QString&) {
        done = true;
        ok = good;
        script = s;
    });
    waitUntil([&] { return done; }, 30000);
    const QDir folder = QFileInfo(script).absoluteDir();
    check(ok && QFile::exists(script) && QFile::exists(folder.filePath("TorchOfBuilding-99.0.0/data/new.txt")),
          "the update downloads, matches its checksum and unpacks");

    // A wrong checksum stops it before anything is unpacked.
    server.files["/sha"] = QByteArray(64, '0');
    done = ok = false;
    QString error;
    updater::prepare(&w, *found, install, [&](bool good, const QString&, const QString& e) {
        done = true;
        ok = good;
        error = e;
    });
    waitUntil([&] { return done; }, 30000);
    check(done && !ok && error.contains("checksum") && !script.isEmpty() && !folder.exists(),
          "a download that does not match its checksum is refused and deleted");

    // Cancel deletes the progress window the download belongs to.
    server.stalled = "/zip";
    auto* window = new QObject;
    done = false;
    updater::prepare(window, *found, install, [&](bool, const QString&, const QString&) { done = true; });
    const QString partial = folder.filePath("package.zip");
    const bool started = waitUntil([&] { return server.stalling && QFile::exists(partial); }, 10000);
    delete window;
    waitUntil([&] { return !folder.exists(); }, 10000);
    check(started && !done && !folder.exists(), "a cancelled download stops and leaves nothing behind");
    qunsetenv("TOB_UPDATE_URL");
}

// The button at the right of the menu bar: a background check shows it without the dialog, a click opens the dialog once,
// Skip hides it and keeps it hidden, and with the setting off nothing is asked.
void checkNotice(QWidget& w, const std::function<void(bool, const QString&)>& check, const updater::Window& on) {
    auto* button = w.findChild<QToolButton*>("updateNotice");
    auto* bar = w.findChild<QToolBar*>();
    if (!button || !bar) return check(false, "the menu bar has the update notice");
    check(button->isHidden(), "no update notice before a check finds one");

    int asked = 0;
    Files server;
    server.listen(QHostAddress::LocalHost);
    const QString base = QString("http://127.0.0.1:%1").arg(server.serverPort());
    const std::string package = updater::packageName("99.0.0").toStdString();
    server.files["/releases?per_page=20"] = QByteArray::fromStdString(
        nlohmann::json::array({{{"tag_name", "v99.0.0"}, {"body", "things"}, {"html_url", "https://example.invalid/release"},
                                {"assets", {{{"name", package}, {"browser_download_url", (base + "/zip").toStdString()}},
                                            {{"name", package + ".sha256"}, {"browser_download_url", (base + "/sha").toStdString()}}}}}}).dump());
    qputenv("TOB_UPDATE_URL", base.toUtf8());
    const auto dialogs = [&] { return w.findChildren<QDialog*>("updateDialog").size(); };
    // Runs a check to its answer.
    const auto run = [&](updater::Asked how, int ms = 10000) {
        const int before = asked;
        updater::run(&w, how, {on.closeForUpdate, [&](const updater::Release* newer) { ++asked; on.notice(newer); }});
        return waitUntil([&] { return asked > before; }, ms);
    };
    const bool answered = run(updater::Asked::Background);
    QApplication::processEvents();
    check(answered && button->isVisible() && button->text().contains("99.0.0") && dialogs() == 0,
          "a background check shows the new version on the menu bar and opens nothing");
    check(bar->width() - button->geometry().right() < 20, "the notice stands at the right end of the menu bar");
    if (const QString shot = qEnvironmentVariable("TOB_UPDATE_SHOT"); !shot.isEmpty()) w.grab().save(shot);
    button->click();
    button->click();
    check(dialogs() == 1, "a click on it opens the update window, once");
    if (auto* skip = w.findChild<QPushButton*>("updateSkip")) skip->click();
    waitUntil([&] { return dialogs() == 0; }, 2000);
    check(button->isHidden() && dialogs() == 0, "Skip this version hides the notice");
    check(run(updater::Asked::Background) && button->isHidden(), "a skipped version stays hidden");

    QSettings().remove("update/skip");
    QSettings().remove("update/lastCheck");
    const bool first = run(updater::Asked::Start) && dialogs() == 1;
    for (auto* d : w.findChildren<QDialog*>("updateDialog")) delete d;
    const bool second = run(updater::Asked::Start) && dialogs() == 0;
    check(first && second && button->isVisible(), "on start the update window opens once a day, the notice shows every time");

    updater::setCheckOnStart(false);
    check(!run(updater::Asked::Background, 300) && !run(updater::Asked::Start, 300), "with Check for updates off the app does not look");
    updater::setCheckOnStart(true);
    QSettings().remove("update/lastCheck");
    on.notice(nullptr);
    QApplication::processEvents();   // the bar hides it when it is laid out next
    check(button->isHidden(), "the notice goes when nothing newer is out");
    qunsetenv("TOB_UPDATE_URL");
}

// The hand-over script on a scratch install: waits for the app to end, copies, keeps the player's files.
void checkSwap(const std::function<void(bool, const QString&)>& check, const QString& scratch, QStringList& lines) {
    const QString folder = QDir(scratch).filePath(QString::fromUtf8("swap/\u0418\u0433\u0440\u044b \u51dd's"));   // letters no one code page has
    const QString from = folder + "/new", install = folder + "/install";
    writeFile(from + "/data/new.txt", "new");
    writeFile(from + "/data/builds/example.json", "new example");
    writeFile(install + "/data/builds/example.json", "old example");
    writeFile(install + "/data/builds/mine.json", "the player's own");
#ifdef Q_OS_WIN
    // A program the script itself never runs (it runs cmd, tasklist, find, ping and robocopy).
    QProcess ended;
    ended.start(QDir(qEnvironmentVariable("SystemRoot", "C:/Windows")).filePath("System32/hostname.exe"));
    ended.waitForStarted();
    const qint64 pid = ended.processId();
    ended.waitForFinished();
    const QString script = updater::writeSwapScript(from, install, pid, "hostname.exe");
    const int code = runCmd(qEnvironmentVariable("ComSpec", "cmd.exe"), {"/c", QDir::toNativeSeparators(script)});
#else
    // A program still running: nothing is replaced before it ends. Then the new version starts.
    writeFile(from + "/" + updater::programName(), "#!/bin/sh\necho started > started.txt\n");
    QFile::setPermissions(from + "/" + updater::programName(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    QProcess app, swap;
    app.start("sleep", {"60"});
    app.waitForStarted();
    const QString image = QFileInfo(QFile::symLinkTarget(QString("/proc/%1/exe").arg(app.processId()))).fileName();   // coreutils, on some
    const QString script = updater::writeSwapScript(from, install, app.processId(), image);
    swap.start("/bin/sh", {script});
    const bool waited = !swap.waitForFinished(1500) && !QFile::exists(install + "/data/new.txt");
    app.kill();
    app.waitForFinished();
    const int code = swap.waitForFinished(30000) ? swap.exitCode() : -1;
    check(waited && readFile(install + "/started.txt") == "started\n" && !QDir(from).exists(),
          "the hand-over waits for the app to close, then starts the new version and tidies up");
#endif
    const QByteArray log = readFile(QDir(QFileInfo(script).absolutePath()).filePath("update.log"));
    check(code == 0 && log.contains("OK") && readFile(install + "/data/new.txt") == "new" &&
              readFile(install + "/data/builds/example.json") == "new example" &&
              readFile(install + "/data/builds/mine.json") == "the player's own",
          "the hand-over copies the new files over the old ones and keeps the player's own");
    if (code != 0 || !log.contains("OK"))
        lines << QString("     hand-over exit %1, log: %2").arg(code).arg(QString::fromLocal8Bit(log).simplified().left(400));
}

} // namespace

// The build as the player left it, reopened by the next version: unsaved edits, the file and the open tabs.
void checkUpdates(QWidget& w, const std::function<void(bool, const QString&)>& check, QStringList& lines) {
    check(w.findChild<QAction*>("checkUpdates") && windowcheck::setting(w, "settingCheckUpdates"),
          "Help has Check for updates and Settings has Check for updates");
    checkVersions(check);
    QTemporaryDir scratch;
    checkDownload(w, check, scratch.path());
    checkSwap(check, scratch.path(), lines);

    auto* mw = qobject_cast<MainWindow*>(&w);
    auto* edit = w.findChild<QTabWidget*>("editTabs");
    auto* result = w.findChild<QTabWidget*>("resultTabs");
    if (!mw || !edit || !result) return check(false, "the window and its tabs are found");
    checkNotice(w, check, mw->updateWindow());
    const nlohmann::json before = mw->build_, savedBefore = mw->saved_;
    const QString pathBefore = mw->buildPath_;
    const bool dirtyBefore = mw->dirty_;
    const int editBefore = edit->currentIndex(), resultBefore = result->currentIndex();
    mw->build_["_comment"] = "resume check";
    mw->setDirty(true);
    edit->setCurrentIndex(2);
    result->setCurrentIndex(1);
    const bool written = mw->writeResume();
    mw->setBuild(before);   // as a fresh start would open
    edit->setCurrentIndex(0);
    result->setCurrentIndex(0);
    const bool resumed = mw->resumeAfterUpdate();
    check(written && resumed && mw->build_.value("_comment", "") == "resume check" && mw->dirty_ &&
              w.windowTitle().contains('*') && mw->buildPath_ == pathBefore && edit->currentIndex() == 2 &&
              result->currentIndex() == 1,
          "after an update the build reopens as it was left: unsaved edits, its file and the open tabs");
    check(!mw->resumeAfterUpdate(), "and only once");
    lines << "     update hand-over left the build at " + QString::fromStdString(mw->build_.value("_comment", ""));
    // Back to the build the rest of the check expects.
    mw->setBuild(before);
    mw->saved_ = savedBefore;
    mw->buildPath_ = pathBefore;
    mw->setDirty(dirtyBefore);
    edit->setCurrentIndex(editBefore);
    result->setCurrentIndex(resultBefore);
}
