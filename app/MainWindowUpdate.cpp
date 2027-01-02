// The window's part of the updates (Updater.h): the menus, the checks and their notice, and the hand-over that reopens the build
// where the player was. Kept out of MainWindow.cpp so its constructor does not grow.
#include "MainWindow.h"
#include "tob/Versions.h"

#include "Preferences.h"
#include "Updater.h"

#include <QAction>
#include <QDir>
#include <QFile>
#include <QMenu>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>

#include <fstream>
#include <optional>

// Next to the autosave: the app's data folder, or TOB_SETTINGS_DIR (dev runs and the window check).
QString MainWindow::resumePath() {
    const QString dir = prefs::dataFolder();
    QDir().mkpath(dir);
    return QDir(dir).filePath("resume_after_update.json");
}

void MainWindow::addUpdateMenus(QMenu* help) {
    QAction* now = help->addAction(tr("Check for updates..."));
    now->setObjectName("checkUpdates");
    connect(now, &QAction::triggered, this, [this] { updater::run(this, updater::Asked::Manual, updateWindow()); });
    // The notice stands at the right end of the menu bar, hidden until a check finds a newer version.
    auto* bar = findChild<QToolBar*>();
    auto* gap = new QWidget;
    gap->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    bar->addWidget(gap);
    auto* button = new QToolButton;
    button->setObjectName("updateNotice");
    theme::onChange(button, [button] { button->setStyleSheet(theme::colouredButton(theme::current().gold, "QToolButton")); });
    updateNotice_ = bar->addWidget(button);
    updateNotice_->setVisible(false);
}

updater::Window MainWindow::updateWindow() {
    return {[this] { return closeForUpdate(); }, [this](const updater::Release* newer) { showUpdateNotice(newer); }};
}

void MainWindow::showUpdateNotice(const updater::Release* newer) {
    updateNotice_->setVisible(newer != nullptr);
    if (!newer) return;
    auto* button = findChild<QToolButton*>("updateNotice");
    // Short ("Update 0.15.3"): without room for it, the bar would put it away behind its overflow button.
    button->setText(tr("Update %1").arg(newer->version.section('-', 0, 0)));
    button->setToolTip(tr("TorchOfBuilding %1 is out (you have %2). Click to see what is new and to update.").arg(newer->version, TOB_VERSION));
    button->disconnect(this);
    connect(button, &QToolButton::clicked, this, [this, release = *newer] { updater::show(this, release, updateWindow()); });
}

void MainWindow::startUpdateCheck() {
    // Only a packaged copy looks by itself (a checkout updates through git); never for the dev hooks.
    if (!updater::isPackaged() || !qEnvironmentVariableIsEmpty("TOB_UITEST") || !qEnvironmentVariableIsEmpty("TOB_SHOT"))
        return;
    QTimer::singleShot(3000, this, [this] { updater::run(this, updater::Asked::Start, updateWindow()); });
    auto* hourly = new QTimer(this);
    connect(hourly, &QTimer::timeout, this, [this] { updater::run(this, updater::Asked::Background, updateWindow()); });
    hourly->start(std::chrono::hours(1));
}

bool MainWindow::closeForUpdate() {
    return leaveVersion() && closeWith(resumeNow());
}

bool MainWindow::closeWith(const nlohmann::json& resume) {
    if (!writeResume(resume)) return false;   // nothing written: the window stays, nothing is lost
    closingForUpdate_ = true;
    if (close()) return true;
    closingForUpdate_ = false;
    QFile::remove(resumePath());
    return false;
}

nlohmann::json MainWindow::resumeNow() {
    commitEdit();   // an edit still waiting for the recalculation pause
    nlohmann::json resume = {
        {"build", loaded_ ? fileBuild() : nlohmann::json()},
        {"saved", tob::withVersions(names().withIds(saved_), savedVersions_)},
        {"path", buildPath_.toStdString()},
        {"dirty", dirty_},
        {"from", TOB_VERSION},
    };
    if (auto* tabs = findChild<QTabWidget*>("editTabs")) resume["editTab"] = tabs->currentIndex();
    if (auto* tabs = findChild<QTabWidget*>("resultTabs")) resume["resultTab"] = tabs->currentIndex();
    return resume;
}

bool MainWindow::writeResume(const nlohmann::json& resume) {
    std::ofstream out(std::filesystem::path(resumePath().toStdWString()));
    out << resume.dump();
    out.close();
    return static_cast<bool>(out);
}

bool MainWindow::resumeAfterUpdate() {
    QFile in(resumePath());
    if (!in.open(QIODevice::ReadOnly)) return false;
    nlohmann::json resume = nlohmann::json::parse(in.readAll().toStdString(), nullptr, false);
    in.close();
    QFile::remove(resumePath());   // one try only: a file the new version cannot read must not come back every start
    if (!resume.is_object() || !resume.contains("build") || !resume["build"].is_object()) return false;
    const std::string from = seasondata::of(resume["build"]);
    std::optional<seasondata::Conversion> converted;
    if (resume.value("convert", false)) converted = convertHere(resume["build"]);
    if (converted) resume["build"]["season"] = season_;
    setBuild(resume["build"]);
    buildPath_ = QString::fromStdString(resume.value("path", std::string()));
    if (resume.contains("saved") && resume["saved"].is_object()) {
        saved_ = resume["saved"];
        savedVersions_ = tob::takeVersions(saved_);
        names().update(saved_);
    }
    setDirty(resume.value("dirty", false));
    removeAutosave();   // the same unsaved changes: no recovery offer on top
    if (auto* tabs = findChild<QTabWidget*>("editTabs")) tabs->setCurrentIndex(resume.value("editTab", tabs->currentIndex()));
    if (auto* tabs = findChild<QTabWidget*>("resultTabs")) tabs->setCurrentIndex(resume.value("resultTab", tabs->currentIndex()));
    if (converted) showConversion(*converted, from);
    if (const QString said = QString::fromStdString(resume.value("said", std::string())); !said.isEmpty()) statusBar()->showMessage(said, 15000);
    if (resume.value("from", std::string()) == TOB_VERSION) return true;   // a restart (restartApp), not an update
    statusBar()->showMessage(tr("Updated from %1 to %2: your build is back as you left it")
                                 .arg(resume.contains("from") ? QString::fromStdString(resume.value("from", std::string())) : tr("an older version"), TOB_VERSION), 15000);
    return true;
}

QString MainWindow::buildsFolder() const {
    if (const QString own = prefs::buildsFolder(); !own.isEmpty() && QDir(own).exists()) return own;   // Settings > Builds
    const QString examples = QDir(seasons_.root).filePath("builds");
    if (!updater::isPackaged()) return examples;
    const QString mine = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).filePath("TorchOfBuilding");
    QDir().mkpath(mine);
    return mine;
}
