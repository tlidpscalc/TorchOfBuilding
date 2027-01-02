// The window's part of Settings (SettingsDialog.h): what a changed setting does to it, and the restart a new interface
// size needs.
#include "MainWindow.h"

#include "LinkHandler.h"

#include "DummyPage.h"
#include "Editors.h"
#include "GameLogWatcher.h"
#include "HeroEditor.h"
#include "PactEditor.h"
#include "Preferences.h"
#include "SettingsDialog.h"
#include "SummaryPage.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QTabWidget>
#include <QTimer>

#include <algorithm>

void MainWindow::openSettings() {
    if (!settings_) {
        settings_ = new SettingsDialog({.applyTheme = &MainWindow::applyTheme,
                                        .autoDps = [this] { return autoDps_; },
                                        .setAutoDps = [this](bool on) { setAutoDps(on); },
                                        .gameLog = [this] { return gameLogPath(false); },
                                        .chooseGameFolder = [this] { chooseGameFolder(); },
                                        .defaultRollChanged = [this] {
                                            if (heroEditor_) heroEditor_->defaultRollChanged();
                                            if (pactEditor_) pactEditor_->buildChanged();
                                        },
                                        .pactLevelChanged = [this] { if (pactEditor_) pactEditor_->buildChanged(); },
                                        .buildsFolder = [this] { return buildsFolder(); },
                                        .openBackups = [this] { return browseBuilds(true, settings_); },
                                        .autosaveChanged = [this] { setAutosaveInterval(); },
                                        .watchChanged = [this] { if (gameLog_) gameLog_->setWatching(readsGameLog()); },
                                        .dummyChanged = [this](const prefs::Dummy& before) {
                                            for (DummyPage* page : {dummy_, advancedDummy_})
                                                if (page) page->takeDefaults(before, prefs::dummy());
                                        },
                                        .resetSummary = [this] { if (summary_) summary_->resetSections(); },
                                        .sizeNeeded = [this] { return sizeNeeded(); },
                                        .restart = [this] { restartApp(); }},
                                       this);
    }
    settings_->refresh();
    settings_->open();
}

void MainWindow::setAutosaveInterval() {
    const int dev = qEnvironmentVariableIntValue("TOB_AUTOSAVE_MS");   // a shorter one for the window check
    autosaveTimer_->setInterval(dev > 0 ? dev : prefs::autosaveSeconds() * 1000);
}

QString MainWindow::lastBuild() const {
    for (const QString& path : QSettings().value("recentBuilds").toStringList())
        if (QFileInfo::exists(path)) return path;
    return {};
}

QSize MainWindow::sizeNeeded() const {
    QSize size = minimumSizeHint();
    const auto* tabs = findChild<QTabWidget*>("editTabs");
    if (prefs::runningScale() > 100 || !tabs || !gearEditor_) return size;
    // Above 100% the Gear tab scrolls (withBanner): the next tallest tab counts then.
    int gear = 0, others = 0;
    for (int i = 0; i < tabs->count(); ++i) {
        const int height = tabs->widget(i)->minimumSizeHint().height();
        int& tallest = tabs->widget(i)->isAncestorOf(gearEditor_) ? gear : others;
        tallest = std::max(tallest, height);
    }
    size.rheight() -= std::max(0, gear - others);
    return size;
}

// As an update does: the build as it is (unsaved edits too) and the open tabs are written aside, and the new start
// reopens them. Nothing is asked or lost.
void MainWindow::restartApp() {
    if (closeForUpdate()) QProcess::startDetached(linkhandler::program(), {});
}
