// The window's part of the feedback features (Feedback.h): menus, the first-start question, the crash report offer and
// opted-in build uploads, and Help's links to the community Discord and the Ko-fi page. Kept out of MainWindow.cpp so its constructor does not grow.
#include "MainWindow.h"

#include "CrashLog.h"
#include "Feedback.h"
#include "GameLog.h"
#include "tob/Versions.h"

#include <QAction>
#include <QClipboard>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QStatusBar>
#include <QMenu>
#include <QMessageBox>
#include <QTimer>
#include <QUrl>

#include <tob/Build.h>

#include <nlohmann/json.hpp>

#ifndef TOB_DISCORD_URL
#define TOB_DISCORD_URL ""
#endif
#ifndef TOB_SUPPORT_URL
#define TOB_SUPPORT_URL ""
#endif

namespace {

// "6.204T", as the DPS panel shows it, for the report's text.
QString dpsText(double dps) {
    if (dps <= 0) return {};
    static const std::pair<double, const char*> kUnits[] = {{1e12, "T"}, {1e9, "B"}, {1e6, "M"}, {1e3, "K"}};
    for (const auto& [scale, unit] : kUnits)
        if (dps >= scale) return QString::number(dps / scale, 'f', 3) + unit;
    return QString::number(dps, 'f', 0);
}

// The dev hooks (window check, screenshots) never see the question or the crash offer.
bool devRun() { return !qEnvironmentVariableIsEmpty("TOB_SHOT") || !qEnvironmentVariableIsEmpty("TOB_UITEST"); }

} // namespace

void MainWindow::addFeedbackMenus(QMenu* help) {
    // The invite link is compiled in (CMake TOB_DISCORD_URL); a build without one shows no entry.
    if (const QString discord = QString::fromUtf8(TOB_DISCORD_URL); !discord.isEmpty()) {
        help->addSeparator();
        QAction* join = help->addAction(tr("Join the Discord..."));
        join->setObjectName("joinDiscord");
        join->setToolTip(tr("Questions, build talk, bug reports and new versions"));
        connect(join, &QAction::triggered, this, [discord] { QDesktopServices::openUrl(QUrl(discord)); });
    }
    if (const QString page = QString::fromUtf8(TOB_SUPPORT_URL); !page.isEmpty()) {
        QAction* support = help->addAction(tr("Support TorchOfBuilding..."));
        support->setObjectName("supportApp");
        support->setToolTip(tr("Leave a tip on Ko-fi. Every feature stays free."));
        connect(support, &QAction::triggered, this, [page] { QDesktopServices::openUrl(QUrl(page)); });
    }
    if (!feedback::enabled()) return;
    help->addSeparator();
    QAction* report = help->addAction(tr("Report a bug..."));
    report->setObjectName("reportBug");
    connect(report, &QAction::triggered, this, [this] {
        ensureResults();
        feedback::openReportDialog(this, this, loaded_ ? &build_ : nullptr, dpsText(headlineDps_));
    });
}

void MainWindow::startFeedback(const nlohmann::json& autosave) {
    if (!feedback::enabled() || devRun()) return;
    const QString record = crashlog::take();
    const bool crashed = feedback::lastRunCrashed() || !record.isEmpty();   // or on its way out, the marker cleared
    feedback::markRunning(true);
    nlohmann::json before = autosave.is_object() ? autosave.value("build", nlohmann::json()) : nlohmann::json();
    tob::takeVersions(before);   // the build alone: its history would only make the report bigger
    QTimer::singleShot(0, this, [this, crashed, record, before] {
        if (crashed) {
            const auto answer = QMessageBox::question(this, tr("TorchOfBuilding closed unexpectedly"),
                                                      tr("TorchOfBuilding closed unexpectedly last time. Send a crash report?"));
            if (answer == QMessageBox::Yes)
                feedback::openCrashDialog(this, record, before.is_object() ? &before : nullptr, loaded_ ? &build_ : nullptr);
        } else if (feedback::consent() == feedback::Consent::Unasked) {
            feedback::askConsent(this);
        }
    });
}

void MainWindow::shareCurrentBuild(const QStringList& logNotes, const std::string* logText) {
    if (!loaded_ || feedback::consent() != feedback::Consent::Yes) return;
    // An import or edit just made waits for the recalculation's pause (recalcTimer_): without it the upload carried the
    // DPS and left-out lines of the build before the import (a shared build's 773 against its 1308, 2026-12-09).
    ensureResults();
    feedback::BuildUpload upload;
    upload.build = &build_;
    upload.dps = headlineDps_;
    if (build_.contains("hero") && build_["hero"].is_string()) upload.hero = QString::fromStdString(build_["hero"].get<std::string>());
    upload.skill = QString::fromStdString(state_->main.name);
    for (const tob::LineReport& l : state_->lines)
        if (!l.ok) upload.unsupported << QString::fromStdString(l.line);
    upload.logNotes = logNotes;
    // The game's own sheet from the log (the last one the game wrote for this character), to compare with the app's.
    nlohmann::json sheet = nlohmann::json::array();
    if (logText)
        for (const gamelog::SheetValue& v : gamelog::gameSheet(*logText))
            sheet.push_back({{"name", v.name}, {"id", v.id}, {"values", v.values}});
    upload.gameSheet = &sheet;
    feedback::shareBuild(this, upload);
}
