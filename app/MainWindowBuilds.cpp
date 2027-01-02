// The window's Open, Save as and Recent: the build browser (BuildBrowser.h) and what a build renamed, moved or deleted there
// means for the one open now.
#include "MainWindow.h"

#include "BuildBrowser.h"
#include "BuildFiles.h"
#include "HeroEditor.h"
#include "SettingsDialog.h"

#include <QAction>
#include <QDir>
#include <QFileInfo>
#include <QMenu>
#include <QSettings>

#include <algorithm>

std::unique_ptr<BuildBrowser> MainWindow::buildBrowser(bool saving, QWidget* parent) {
    using Kind = BuildBrowser::Place::Kind;
    const QString mine = buildsFolder(), examples = QDir(seasons_.root).filePath("builds");
    std::vector<BuildBrowser::Place> places{{Kind::Mine, mine}};
    if (!saving) {
        if (!buildfiles::isIn(examples, mine)) places.push_back({Kind::Examples, examples});
        places.push_back({Kind::Backups, buildfiles::backupsFolder()});
    }
    BuildBrowser::Window window{.treeTitle = [this](const std::string& tree) { return heroEditor_ ? heroEditor_->treeTitle(tree) : QString::fromStdString(tree); },
                                .moved = [this](const QString& from, const QString& to) { buildMoved(from, to); },
                                .deleted = [this](const QString& path) { buildDeleted(path); },
                                .trash = {}};
    return std::make_unique<BuildBrowser>(saving ? BuildBrowser::Mode::Save : BuildBrowser::Mode::Open, std::move(places), buildPath_, std::move(window), parent);
}

void MainWindow::openBuild() { browseBuilds(false, this); }

// Whether another build was opened.
bool MainWindow::browseBuilds(bool backups, QWidget* parent) {
    const auto browser = buildBrowser(false, parent);
    if (backups) browser->showPlace(BuildBrowser::Place::Kind::Backups);
    if (browser->exec() != QDialog::Accepted || !confirmDiscard()) return false;
    loadBuildPath(browser->chosen());
    return true;
}

bool MainWindow::saveBuildAs() {
    const auto browser = buildBrowser(true, this);
    browser->setName(buildPath_.isEmpty() ? QString("new_build") : QFileInfo(buildPath_).completeBaseName());
    if (browser->exec() != QDialog::Accepted) return false;
    const QString before = std::exchange(buildPath_, browser->chosen());
    if (saveBuild()) return true;
    buildPath_ = before;   // not written: still the build it was
    return false;
}

// A build or a folder of builds has a new path: the open build, Recent and the autosave go with it.
void MainWindow::buildMoved(const QString& from, const QString& to) {
    auto now = [&](const QString& path) {
        const QString full = QDir::cleanPath(QFileInfo(path).absoluteFilePath()), old = QDir::cleanPath(QFileInfo(from).absoluteFilePath());
        return path.isEmpty() || !buildfiles::isIn(path, from) ? path : QFileInfo(to).absoluteFilePath() + full.mid(old.size());
    };
    QStringList recent = QSettings().value("recentBuilds").toStringList();
    std::transform(recent.begin(), recent.end(), recent.begin(), now);
    QSettings().setValue("recentBuilds", recent);
    parkedMoved(now);
    if (const QString path = now(buildPath_); path != buildPath_) {
        buildPath_ = path;
        setDirty(dirty_);   // the title
        writeAutosave();
    }
}

// The open build's file is gone: what is on screen is all there is of it, so closing asks to save it.
void MainWindow::buildDeleted(const QString& path) {
    parkedDeleted(path);
    if (!buildPath_.isEmpty() && buildfiles::isIn(buildPath_, path)) setDirty(true);
}

void MainWindow::addRecent(const QString& path) {
    QSettings settings;
    QStringList list = settings.value("recentBuilds").toStringList();
    const QString full = QFileInfo(path).absoluteFilePath();
    list.removeAll(full);
    list.prepend(full);
    while (list.size() > 10) list.removeLast();
    settings.setValue("recentBuilds", list);
}

// Builds that no longer exist are dropped from the list.
void MainWindow::fillRecentMenu() {
    recentMenu_->clear();
    QSettings settings;
    QStringList list = settings.value("recentBuilds").toStringList();
    list.erase(std::remove_if(list.begin(), list.end(), [](const QString& p) { return !QFileInfo::exists(p); }), list.end());
    settings.setValue("recentBuilds", list);
    if (list.isEmpty()) recentMenu_->addAction(tr("(No recent builds)"))->setEnabled(false);
    for (const QString& path : list) {
        QAction* a = recentMenu_->addAction(QFileInfo(path).fileName());
        a->setToolTip(buildfiles::shown(path));
        connect(a, &QAction::triggered, this, [this, path] {
            if (confirmDiscard()) loadBuildPath(path);
        });
    }
    recentMenu_->setToolTipsVisible(true);
    if (!list.isEmpty()) {
        recentMenu_->addSeparator();
        connect(recentMenu_->addAction(tr("Clear list")), &QAction::triggered, this, [] { QSettings().remove("recentBuilds"); });
    }
}
