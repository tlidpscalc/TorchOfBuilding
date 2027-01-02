#include "Updater.h"

#include <QApplication>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDate>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

#include <nlohmann/json.hpp>

#include <optional>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#ifndef TOB_VERSION
#define TOB_VERSION "0.0.0-dev"
#endif

namespace updater {

namespace {

constexpr const char* kReleasesBase = "https://api.github.com/repos/tlidpscalc/TorchOfBuilding";

QNetworkAccessManager& network() {
    static QNetworkAccessManager* manager = new QNetworkAccessManager;   // lives as long as the app
    return *manager;
}

QNetworkRequest request(const QString& url) {
    QNetworkRequest r{QUrl(url)};
    r.setHeader(QNetworkRequest::UserAgentHeader, QString("TorchOfBuilding/" TOB_VERSION));
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    r.setTransferTimeout(60'000);
    return r;
}

QString releasesBase() {
    QString url = qEnvironmentVariable("TOB_UPDATE_URL");
    if (url.isEmpty()) url = kReleasesBase;
    while (url.endsWith('/')) url.chop(1);
    return url;
}

// "0.10.0-alpha.3" -> {0, 10, 0} and {"alpha", "3"}.
void splitVersion(QString v, QList<int>& core, QStringList& pre) {
    if (v.startsWith('v') || v.startsWith('V')) v.remove(0, 1);
    v = v.section('+', 0, 0);   // build metadata does not order
    const QString main = v.section('-', 0, 0), rest = v.section('-', 1);
    for (const QString& part : main.split('.')) core << part.toInt();
    while (core.size() < 3) core << 0;
    if (!rest.isEmpty()) pre = rest.split('.');
}

bool writable(const QString& dir) {
    QFile probe(QDir(dir).filePath(".update_probe"));
    if (!probe.open(QIODevice::WriteOnly)) return false;
    probe.close();
    probe.remove();
    return true;
}

// The folder in the unpacked package that holds the app (package.ps1 zips one folder, TorchOfBuilding-<v>).
QString packageRoot(const QString& unpacked) {
    if (QFile::exists(QDir(unpacked).filePath(programName()))) return unpacked;
    for (const QFileInfo& sub : QDir(unpacked).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (QFile::exists(QDir(sub.filePath()).filePath(programName()))) return sub.filePath();
    return {};
}

std::optional<Release> newestOf(const nlohmann::json& list) {
    std::optional<Release> best;
    if (!list.is_array()) return best;
    for (const auto& r : list) {
        if (!r.is_object() || r.value("draft", false) || !r.contains("tag_name") || !r["tag_name"].is_string()) continue;
        Release rel;
        rel.version = QString::fromStdString(r["tag_name"].get<std::string>());
        if (rel.version.startsWith('v')) rel.version.remove(0, 1);
        if (r.contains("body") && r["body"].is_string()) rel.notes = QString::fromStdString(r["body"].get<std::string>());
        if (r.contains("html_url") && r["html_url"].is_string()) rel.page = QString::fromStdString(r["html_url"].get<std::string>());
        const QString zipName = packageName(rel.version);
        for (const auto& a : r.value("assets", nlohmann::json::array())) {
            if (!a.is_object() || !a.contains("name") || !a.contains("browser_download_url")) continue;
            const QString name = QString::fromStdString(a["name"].get<std::string>());
            const QString url = QString::fromStdString(a["browser_download_url"].get<std::string>());
            if (name == zipName) {
                rel.zipUrl = url;
                rel.zipSize = a.value("size", 0LL);
            } else if (name == zipName + ".sha256") {
                rel.sha256Url = url;
            }
        }
        if (rel.zipUrl.isEmpty() || rel.sha256Url.isEmpty()) continue;
        if (compareVersions(rel.version, currentVersion()) > 0 && (!best || compareVersions(rel.version, best->version) > 0))
            best = rel;
    }
    return best;
}

QString sha256Of(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(&f);
    return QString::fromLatin1(hash.result().toHex());
}

// Unpacks with the system's own tar (Windows' reads zip), then checks the result and writes the hand-over script.
void unpack(QObject* context, const QString& zip, const QString& folder, const QString& install, Prepared done) {
    auto* tar = new QProcess(context);
    QObject::connect(tar, &QProcess::finished, context, [=](int code, QProcess::ExitStatus status) {
        tar->deleteLater();
        const QString root = packageRoot(folder);
        if (status != QProcess::NormalExit || code != 0 || root.isEmpty())
            return done(false, {}, "Could not unpack the download (" + QString::fromLocal8Bit(tar->readAllStandardError()).trimmed() + ")");
        done(true, writeSwapScript(root, install, QCoreApplication::applicationPid(),
                                   QFileInfo(QCoreApplication::applicationFilePath()).fileName()), {});
    });
    QObject::connect(tar, &QProcess::errorOccurred, context, [=](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;   // anything else ends in finished
        tar->deleteLater();
        done(false, {}, "Could not unpack the download (" + tar->errorString() + ")");
    });
#ifdef Q_OS_WIN
    const QString program = QDir(qEnvironmentVariable("SystemRoot", "C:\\Windows")).filePath("System32/tar.exe");
#else
    const QString program = "tar";
#endif
    tar->setWorkingDirectory(folder);   // names no path: Windows' tar reads its arguments in the PC's code page
    tar->start(program, {"-xf", QFileInfo(zip).fileName()});
}

void startHidden(const QString& script) {
    QProcess process;
#ifdef Q_OS_WIN
    process.setProgram(qEnvironmentVariable("ComSpec", "cmd.exe"));
    process.setArguments({"/c", QDir::toNativeSeparators(script)});
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* a) { a->flags |= CREATE_NO_WINDOW; });
#else
    process.setProgram("/bin/sh");
    process.setArguments({script});
#endif
    process.startDetached();
}

} // namespace

int compareVersions(const QString& a, const QString& b) {
    QList<int> ca, cb;
    QStringList pa, pb;
    splitVersion(a, ca, pa);
    splitVersion(b, cb, pb);
    for (int i = 0; i < 3; ++i)
        if (ca[i] != cb[i]) return ca[i] < cb[i] ? -1 : 1;
    if (pa.isEmpty() || pb.isEmpty()) return pa.isEmpty() == pb.isEmpty() ? 0 : (pa.isEmpty() ? 1 : -1);
    for (qsizetype i = 0; i < std::min(pa.size(), pb.size()); ++i) {
        bool na = false, nb = false;
        const int ia = pa[i].toInt(&na), ib = pb[i].toInt(&nb);
        if (na && nb && ia != ib) return ia < ib ? -1 : 1;
        if (na != nb) return na ? -1 : 1;   // numbers order before words
        if (!na && pa[i] != pb[i]) return pa[i] < pb[i] ? -1 : 1;
    }
    return pa.size() == pb.size() ? 0 : (pa.size() < pb.size() ? -1 : 1);
}

QString currentVersion() { return QString(TOB_VERSION); }

QString installDir() { return QCoreApplication::applicationDirPath(); }

QString packageName(const QString& version) {
#ifdef Q_OS_WIN
    return "TorchOfBuilding-" + version + ".zip";
#else
    return "TorchOfBuilding-" + version + "-linux-app-x64.tar.gz";
#endif
}

QString programName() {
#ifdef Q_OS_WIN
    return "TorchOfBuilding.exe";
#else
    return "TorchOfBuilding";
#endif
}

bool isPackaged() { return QFile::exists(QDir(installDir()).filePath("data/package.json")); }

void check(QObject* context, Found found) {
    QNetworkRequest r = request(releasesBase() + "/releases?per_page=20");
    r.setRawHeader("Accept", "application/vnd.github+json");
    QNetworkReply* reply = network().get(r);
    QPointer<QObject> alive(context);
    QObject::connect(reply, &QNetworkReply::finished, reply, [reply, alive, found] {
        reply->deleteLater();
        if (!alive) return;
        if (reply->error() != QNetworkReply::NoError) return found(false, nullptr, reply->errorString());
        const auto list = nlohmann::json::parse(reply->readAll().toStdString(), nullptr, false);
        if (list.is_discarded()) return found(false, nullptr, QCoreApplication::translate("Updater", "The release list could not be read"));
        const auto best = newestOf(list);
        found(true, best ? &*best : nullptr, {});
    });
}

void prepare(QObject* context, const Release& release, const QString& install, Prepared finished,
             std::function<void(qint64, qint64)> progress) {
#ifdef Q_OS_WIN
    const QString folder = QDir(QDir::tempPath()).filePath("TorchOfBuilding-update-" + release.version);
#else
    const QString folder = QDir(install).filePath(".update");
#endif
    const Prepared done = [folder, finished](bool ok, const QString& script, const QString& error) {
        if (!ok) QDir(folder).removeRecursively();
        finished(ok, script, error);
    };
    QDir(folder).removeRecursively();
    QDir().mkpath(folder);
    const QString zip = QDir(folder).filePath("package.zip");
    QPointer<QObject> alive(context);
    // The checksum first (a few bytes), then the zip, written to disk as it arrives.
    QNetworkReply* sumReply = network().get(request(release.sha256Url));
    QObject::connect(sumReply, &QNetworkReply::finished, sumReply, [=] {
        sumReply->deleteLater();
        if (!alive) return;
        if (sumReply->error() != QNetworkReply::NoError) return done(false, {}, "Checksum: " + sumReply->errorString());
        const QString expected = QString::fromLatin1(sumReply->readAll()).trimmed().section(QRegularExpression("\\s+"), 0, 0).toLower();
        auto* file = new QFile(zip);
        if (!file->open(QIODevice::WriteOnly)) {
            delete file;
            return done(false, {}, "Cannot write " + zip);
        }
        QNetworkReply* zipReply = network().get(request(release.zipUrl));
        QObject::connect(alive.data(), &QObject::destroyed, zipReply, &QNetworkReply::abort);   // Cancel
        QObject::connect(zipReply, &QNetworkReply::readyRead, zipReply, [zipReply, file] { file->write(zipReply->readAll()); });
        if (progress) QObject::connect(zipReply, &QNetworkReply::downloadProgress, alive.data(), progress);
        QObject::connect(zipReply, &QNetworkReply::finished, zipReply, [=] {
            zipReply->deleteLater();
            file->write(zipReply->readAll());
            file->close();
            delete file;
            if (!alive) return void(QDir(folder).removeRecursively());
            if (zipReply->error() != QNetworkReply::NoError) return done(false, {}, "Download: " + zipReply->errorString());
            if (expected.isEmpty() || sha256Of(zip) != expected) return done(false, {}, QCoreApplication::translate("Updater", "The download does not match its checksum"));
            unpack(alive.data(), zip, folder, install, done);
        });
    });
}

#ifdef Q_OS_WIN
QString writeSwapScript(const QString& from, const QString& install, qint64 pid, const QString& image) {
    const QString script = QDir(QFileInfo(from).absolutePath()).filePath("apply_update.cmd");
    const QString src = QDir::toNativeSeparators(QDir(from).absolutePath());
    const QString dst = QDir::toNativeSeparators(QDir(install).absolutePath());
    const QString exe = dst + "\\TorchOfBuilding.exe";
    QString text = QString(
        "@echo off\r\n"
        "setlocal\r\n"
        // The script is UTF-8: cmd would read a folder's other letters (a Windows user's name) in the console's code page.
        "chcp 65001 >nul\r\n"
        "set \"LOG=%~dp0update.log\"\r\n"
        "echo Updating TorchOfBuilding in \"%2\" > \"%LOG%\"\r\n"
        // Wait for the app (process %3, %5) to close; ping as a one-second sleep (timeout needs a console).
        ":wait\r\n"
        "tasklist /FI \"PID eq %3\" /FI \"IMAGENAME eq %5\" /NH 2>nul | find \" %3 \" >nul\r\n"
        "if not errorlevel 1 (ping -n 2 127.0.0.1 >nul & goto wait)\r\n"
        // Copy the new files over the old ones; files the player made stay (no /MIR). /IS /IT: every file is copied, even
        // one robocopy would call the same (equal size and time) and skip. Below 8 is success.
        "robocopy \"%1\" \"%2\" /E /IS /IT /R:10 /W:1 /NP /NFL /NDL >> \"%LOG%\"\r\n"
        "if errorlevel 8 (echo FAILED >> \"%LOG%\" & goto end)\r\n"
        "echo OK >> \"%LOG%\"\r\n"
        "if exist \"%4\" start \"\" \"%4\"\r\n"
        ":end\r\n"
        "endlocal\r\n").arg(src, dst, QString::number(pid), exe, image);
    QFile f(script);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(text.toUtf8());
    return script;
}
#else
QString writeSwapScript(const QString& from, const QString& install, qint64 pid, const QString& image) {
    const QString script = QDir(QFileInfo(from).absolutePath()).filePath("apply_update.sh");
    auto quoted = [](QString path) { return "'" + path.replace("'", "'\\''") + "'"; };
    // Each file is moved over the old one: at once, with no room needed on the disk, and a file still in use stays whole for
    // whoever has it open. A move that fails leaves the old file, and the app is started again either way.
    const QString text = QString(R"(#!/bin/sh
from=%1
install=%2
log=%3
echo "Updating TorchOfBuilding in $install" > "$log"
# Wait for the app to close.
while exe=$(readlink "/proc/%4/exe") && [ "${exe##*/}" = %5 ]; do sleep 0.2; done
export install
if cd "$from" && find . -type d -exec sh -c 'for d; do mkdir -p "$install/$d" || exit 1; done' sh {} + >> "$log" 2>&1 &&
    find . ! -type d -exec sh -c 'for f; do mv -f "$f" "$install/$f" || exit 1; done' sh {} + >> "$log" 2>&1; then
    echo OK >> "$log"
else
    echo FAILED >> "$log"
fi
cd "$install" && rm -rf "$from" "$(dirname "$log")/package.zip"
[ ! -x ./%6 ] || exec ./%6 > /dev/null 2>&1
)").arg(quoted(QDir(from).absolutePath()), quoted(QDir(install).absolutePath()), quoted(QDir(QFileInfo(from).absolutePath()).filePath("update.log")),
        QString::number(pid), quoted(image), programName());
    QFile f(script);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(QFile::encodeName(text));
    return script;
}
#endif

bool checkOnStart() { return QSettings().value("update/checkOnStart", true).toBool(); }

void setCheckOnStart(bool on) { QSettings().setValue("update/checkOnStart", on); }

void run(QWidget* window, Asked asked, const Window& on) {
    const bool manual = asked == Asked::Manual;
    if (!manual && !checkOnStart()) return;
    bool dialog = manual;
    if (asked == Asked::Start) {
        QSettings settings;
        const QString today = QDate::currentDate().toString(Qt::ISODate);
        dialog = settings.value("update/lastCheck").toString() != today;
        settings.setValue("update/lastCheck", today);
    }
    check(window, [window, manual, dialog, on](bool ok, const Release* newer, const QString& error) {
        if (!ok) {
            if (manual) QMessageBox::warning(window, QCoreApplication::translate("Updater", "Check for updates"), QCoreApplication::translate("Updater", "Could not check for updates: %1").arg(error));
            return;
        }
        const bool skipped = newer && QSettings().value("update/skip").toString() == newer->version;
        on.notice(skipped ? nullptr : newer);
        if (!newer) {
            if (manual) QMessageBox::information(window, QCoreApplication::translate("Updater", "Check for updates"), QCoreApplication::translate("Updater", "TorchOfBuilding %1 is the newest version.").arg(TOB_VERSION));
            return;
        }
        if (dialog && (manual || !skipped)) show(window, *newer, on);
    });
}

namespace {

// Downloads and applies `release` from the dialog, with a progress window; the app closes once it is ready.
void applyUpdate(QWidget* window, const Release& release, std::function<bool()> closeForUpdate) {
    auto* bar = new QProgressDialog(QCoreApplication::translate("Updater", "Downloading TorchOfBuilding %1...").arg(release.version), QCoreApplication::translate("Updater", "Cancel"), 0, 100, window);
    bar->setObjectName("updateProgress");
    bar->setWindowTitle(QCoreApplication::translate("Updater", "Update"));
    bar->setAttribute(Qt::WA_DeleteOnClose);
    bar->setMinimumDuration(0);
    bar->setAutoClose(false);
    bar->setAutoReset(false);
    bar->show();
    QObject::connect(bar, &QProgressDialog::canceled, bar, &QObject::deleteLater);   // Cancel only hides it by itself
    QPointer<QProgressDialog> live(bar);
    prepare(bar, release, installDir(),
            [window, live, closeForUpdate](bool ok, const QString& script, const QString& error) {
                if (live) live->close();
                if (!ok) return void(QMessageBox::warning(window, QCoreApplication::translate("Updater", "Update"), QCoreApplication::translate("Updater", "The update was not applied: %1").arg(error)));
                // The window keeps the build to reopen and closes; the script starts only if it really closed.
                if (closeForUpdate()) startHidden(script);
                else QFileInfo(script).absoluteDir().removeRecursively();
            },
            [live](qint64 got, qint64 total) {
                if (live && total > 0) live->setValue(static_cast<int>(got * 100 / total));
            });
}

} // namespace

void show(QWidget* window, const Release& release, const Window& on) {
    if (auto* open = window->findChild<QDialog*>("updateDialog")) {
        open->raise();
        return open->activateWindow();
    }
    auto* dialog = new QDialog(window);
    dialog->setObjectName("updateDialog");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QCoreApplication::translate("Updater", "Update available"));
    auto* layout = new QVBoxLayout(dialog);
    layout->addWidget(new QLabel(QCoreApplication::translate("Updater", "<b>TorchOfBuilding %1</b> is available (you have %2).").arg(release.version, TOB_VERSION)));
    auto* notes = new QTextBrowser;
    notes->setMarkdown(release.notes);
    notes->setOpenExternalLinks(true);
    layout->addWidget(notes);
    // A copy from a release zip in a folder it may write updates itself; anything else gets the download page.
    const bool inPlace = isPackaged() && writable(installDir());
    if (!inPlace)
        layout->addWidget(new QLabel(isPackaged() ? QCoreApplication::translate("Updater", "This folder cannot be written to: download the new version from its page.")
                                                  : QCoreApplication::translate("Updater", "Download the new version from its page.")));
    auto* buttons = new QDialogButtonBox;
    QPushButton* update = buttons->addButton(inPlace ? QCoreApplication::translate("Updater", "Update now") : QCoreApplication::translate("Updater", "Open download page"), QDialogButtonBox::AcceptRole);
    update->setObjectName("updateNow");
    QPushButton* skip = buttons->addButton(QCoreApplication::translate("Updater", "Skip this version"), QDialogButtonBox::DestructiveRole);
    skip->setObjectName("updateSkip");
    buttons->addButton(QCoreApplication::translate("Updater", "Later"), QDialogButtonBox::RejectRole);
    layout->addWidget(buttons);
    QObject::connect(skip, &QPushButton::clicked, dialog, [dialog, release, on] {
        QSettings().setValue("update/skip", release.version);
        on.notice(nullptr);
        dialog->close();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    QObject::connect(update, &QPushButton::clicked, dialog, [dialog, window, release, inPlace, on] {
        dialog->close();
        if (inPlace) applyUpdate(window, release, on.closeForUpdate);
        else QDesktopServices::openUrl(QUrl(release.page));
    });
    dialog->resize(560, 420);
    dialog->show();
}

} // namespace updater
