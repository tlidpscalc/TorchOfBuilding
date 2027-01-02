// The window's part of torchofbuilding:// links (LinkHandler.h): links handed over by a later
// start, and the link this copy was started with. Kept out of MainWindow.cpp so its constructor does not grow.
#include "MainWindow.h"

#include "BuildLinks.h"
#include "LinkHandler.h"
#include "ShareCode.h"

#include <QMessageBox>
#include <QStatusBar>
#include <QTimer>

#include <nlohmann/json.hpp>

void MainWindow::startLinks() {
    linkhandler::registerScheme();
    linkhandler::listen(this, [this](const QString& link) { openLink(link); });
    // After the constructor: the start build first, then the link replaces it.
    if (const QString link = linkhandler::startLink(); !link.isEmpty())
        QTimer::singleShot(0, this, [this, link] { openLink(link); });
}

void MainWindow::openLink(const QString& link) {
    if (isMinimized()) showNormal();
    raise();
    activateWindow();
    auto failed = [this](const QString& why) {
        auto* box = new QMessageBox(QMessageBox::Warning, tr("Open link"), why, QMessageBox::Ok, this);
        box->setObjectName("linkError");
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
    };
    const auto target = linkhandler::parse(link);
    if (!target) return failed(tr("That link is not one TorchOfBuilding can open:\n") + link.left(200));
    if (!confirmDiscard()) return;
    auto open = [this, failed](const QString& code) {
        const auto build = sharecode::decode(code);
        if (!build) return failed(tr("The link did not hold a TorchOfBuilding build this version can read."));
        if (opensInItsSeason(*build, {}, true, tr("Opened the build from the link (not saved yet)"))) return;
        buildPath_.clear();
        setBuild(*build);
        setDirty(true);   // not saved anywhere yet
        statusBar()->showMessage(tr("Opened the build from the link (not saved yet)"), 5000);
        setProperty("linkOpened", property("linkOpened").toInt() + 1);   // for the window check
    };
    if (!target->code.isEmpty()) return open(target->code);
    if (!buildlinks::enabled()) return failed(tr("Build links are turned off in this copy of TorchOfBuilding."));
    statusBar()->showMessage(tr("Fetching the build from TLI Companion..."));
    buildlinks::fetchCode(this, target->id, [this, open, failed](bool ok, const QString& codeOrError) {
        statusBar()->clearMessage();
        if (!ok) return failed(tr("Could not open the link: ") + codeOrError);
        open(codeOrError);
    });
}
