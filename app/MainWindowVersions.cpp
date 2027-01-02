// The window's part of build versions (tob/Versions.h, VersionsDialog.h): the toolbar's Versions menu, releasing, looking at
// a version while the build waits, and what Save and the share codes carry.
//
// The versions are kept beside the build (versions_), never in it: setBuild takes them out of a build that opens, fileBuild
// puts them back as it is written. So no Undo step, DPS calculation or search carries the history.
#include "MainWindow.h"

#include "BuildBrowser.h"
#include "BuildFiles.h"
#include "CheckColour.h"
#include "LoadoutBar.h"
#include "NotesPage.h"
#include "ConfigPage.h"
#include "Editors.h"
#include "FollowerEditor.h"
#include "PactEditor.h"
#include "Preferences.h"
#include "ReadOnlyGuard.h"
#include "SlateEditor.h"
#include "TalentEditor.h"
#include "ShareCode.h"
#include "UpgradesPage.h"
#include "VersionsDialog.h"
#include "HeroEditor.h"
#include "tob/Loadouts.h"
#include "tob/Upgrades.h"

#include <QAction>
#include <QClipboard>
#include <QDate>
#include <QFileInfo>
#include <QGuiApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>

#include <cmath>
#include <limits>
#include <optional>

void MainWindow::addVersionsMenu(QMenu* menu) {
    menu->setToolTipsVisible(true);
    releaseAction_ = menu->addAction(tr("Create build snapshot..."));
    releaseAction_->setObjectName("releaseVersion");
    releaseAction_->setToolTip(tr("Keep the build as it is now under a name; your file and share codes carry every snapshot"));
    connect(releaseAction_, &QAction::triggered, this, &MainWindow::releaseVersion);
    QAction* history = menu->addAction(tr("Compare build snapshots..."));
    history->setObjectName("versionHistoryOpen");
    history->setToolTip(tr("Every snapshot, what each one changed, and a look at any of them"));
    connect(history, &QAction::triggered, this, [this] { openVersionHistory(); });
    // Over the tabs while a version is looked at.
    addToolBarBreak();
    versionBar_ = addToolBar(tr("Snapshot"));
    versionBar_->setObjectName("versionBar");
    versionBar_->setMovable(false);
    versionBar_->toggleViewAction()->setVisible(false);   // not one to turn off from the toolbars' right-click menu
    auto* box = new QFrame;   // a banner: nobody should miss that this is not their build (owner, 2027-01-01)
    box->setObjectName("versionBanner");
    auto* row = new QHBoxLayout(box);
    row->setContentsMargins(10, 4, 6, 4);
    row->setSpacing(10);
    auto* title = new QLabel(tr("Viewing build snapshot - Read Only"));
    title->setObjectName("versionTitle");
    row->addWidget(title);
    versionText_ = new QLabel;
    versionText_->setObjectName("versionText");
    versionText_->setTextFormat(Qt::PlainText);
    const auto style = [box] {
        box->setStyleSheet(QString("#versionBanner { background: %1; border: 1px solid %2; border-radius: %3px; } #versionBanner QLabel { color: %4; background: transparent; }"
                                   " #versionTitle { font-weight: bold; }")
                               .arg(checkcolour::kBannerBackground, checkcolour::name()).arg(theme::radius()).arg(checkcolour::kBannerText));
    };
    theme::onChange(box, style);
    style();
    row->addWidget(versionText_, 1);
    auto button = [&](const char* name, const QString& text, const QString& tip, std::function<void()> run) {
        auto* b = new QPushButton(text);
        b->setObjectName(name);
        b->setToolTip(tip);
        connect(b, &QPushButton::clicked, this, std::move(run));
        row->addWidget(b);
    };
    button("versionBarRestore", tr("Continue from it"), tr("Make this snapshot the current build, to play on from there (one Undo step)"),
           [this] { if (parked_) continueFromVersion(parked_->index); });
    button("versionBarBack", tr("Back to the current build"), tr("Your build as you left it"), [this] { leaveVersion(); });
    versionBar_->addWidget(box);
    versionBar_->hide();
    addSeasonBar();
}

const nlohmann::json& MainWindow::currentBuild() const { return parked_ ? parked_->build : build_; }
const nlohmann::json& MainWindow::versions() const { return parked_ ? parked_->versions : versions_; }

// The build as it is written to a file: with the ids of its names, its season and its versions.
nlohmann::json MainWindow::fileBuild() { return tob::withVersions(names().withIds(build_), versions_); }

bool MainWindow::changedSinceSave() const { return !parked_ && (build_ != saved_ || versions_ != savedVersions_); }

bool MainWindow::onlyLooksAt(const nlohmann::json& build) const { return build == saved_ || tob::switchLoadout(saved_, tob::activeLoadout(build)) == build; }

void MainWindow::takeBackEdit() {
    applyBuild(committed_, true);
    setDirty(false);
    updateHistoryActions();
    sayReadOnly();
}

void MainWindow::sayReadOnly() {
    if (!parked_) return;
    versionText_->setText(tr("This snapshot cannot be changed. Press \"Continue from it\" to build on it."));
    readOnlySaid_->start();
}

void MainWindow::guardSnapshots() {
    readOnly_ = new ReadOnlyGuard(this, [this] { sayReadOnly(); });
    for (QWidget* page : std::initializer_list<QWidget*>{heroEditor_, talentEditor_, slateEditor_, pactEditor_, followerEditor_, skillsEditor_, gearEditor_, configPage_, notes_})
        readOnly_->guard(page);
    readOnlySaid_ = new QTimer(this);   // then the snapshot's name again
    readOnlySaid_->setSingleShot(true);
    readOnlySaid_->setInterval(5000);
    connect(readOnlySaid_, &QTimer::timeout, this, [this] { if (parked_) versionText_->setText(parked_->version); });
}

void MainWindow::showVersions() {
    if (!loadouts_) return;
    std::vector<LoadoutBar::Version> list;
    for (const tob::VersionInfo& v : tob::versionList(versions())) list.push_back({QString::fromStdString(v.name), v.dps});
    loadouts_->setVersions(std::move(list), parked_ ? parked_->index : -1, parked_ ? parked_->build : nlohmann::json());
}

// The build is not as its newest version was released.
bool MainWindow::changedSinceRelease() {
    const auto newest = tob::versionBuild(versions(), static_cast<int>(versions().size()) - 1);
    return !newest || !nameids::sameButSeason(*newest, names().withIds(currentBuild()));
}

void MainWindow::setVersions(nlohmann::json versions) {
    if (parked_) {
        parked_->versions = std::move(versions);
        parked_->dirty = parked_->build != parked_->saved || parked_->versions != parked_->savedVersions;
        writeAutosave();
    } else {
        versions_ = std::move(versions);
        setDirty(changedSinceSave());
    }
    showVersions();
    if (versionHistory_) versionHistory_->refresh();
}

void MainWindow::releaseVersion() {
    if (!loaded_ || parked_) return;
    commitEdit();
    ensureResults();
    const auto list = tob::versionList(versions_);
    const int level = build_.contains("character_level") && build_["character_level"].is_number() ? build_["character_level"].get<int>() : 0;
    const double dps = tobDps(build_);
    QStringList about;
    if (!list.empty() && !changedSinceRelease()) about << tr("Nothing has changed since \"%1\" was created.").arg(QString::fromStdString(list.back().name));
    about << tr("The whole build is kept as it is now, with its loadouts, inventories and notes. Share codes carry every snapshot.");
    VersionDialog dialog(tr("Create build snapshot"), about.join("\n"), tr("Snapshot %1").arg(list.size() + 1), {}, tr("Create build snapshot"), versionHistory_ && versionHistory_->isVisible() ? static_cast<QWidget*>(versionHistory_) : this);
    if (dialog.exec() != QDialog::Accepted) return;
    tob::VersionInfo info{.name = dialog.name(), .note = dialog.note(), .date = QDate::currentDate().toString(Qt::ISODate).toStdString(), .level = level, .dps = {}};
    if (std::isfinite(dps) && dps > 0) info.dps = dps;
    setVersions(tob::addVersion(versions_, names().withIds(build_), info));
    statusBar()->showMessage(tr("Snapshot \"%1\" created. Save keeps it in the build's file; Copy share code sends it with the others.").arg(QString::fromStdString(tob::versionList(versions_).back().name)), 15000);
}

double MainWindow::tobDps(const nlohmann::json& build) const {
    try {
        return tob::buildDps(data_, build);
    } catch (const std::exception&) {
        return std::numeric_limits<double>::quiet_NaN();
    }
}

void MainWindow::openVersionHistory() {
    if (!loaded_ || !heroEditor_) return;
    commitEdit();
    if (!versionHistory_)
        versionHistory_ = new VersionHistory({.build = [this]() -> const nlohmann::json& { return currentBuild(); },
                                              .versions = [this]() -> const nlohmann::json& { return versions(); },
                                              .dps = [this](const nlohmann::json& b) { return tobDps(b); },
                                              .updateNames = [this](nlohmann::json& b) { names().update(b); },
                                              .sources = {gearEditor_, heroEditor_, skillsEditor_, slateEditor_, &craftData_, &data_.skills, &data_.boards},
                                              .changed = [this] { return changedSinceRelease(); },
                                              .release = [this] { releaseVersion(); },
                                              .view = [this](int i) { if (viewVersion(i)) versionHistory_->accept(); },
                                              .restore = [this](int i) { if (continueFromVersion(i)) versionHistory_->accept(); },
                                              .setVersions = [this](nlohmann::json v) { setVersions(std::move(v)); },
                                              .season = [this](const nlohmann::json& b) { return seasondata::of(b) == season_ ? QString() : QString::fromStdString(seasondata::of(b)); }},
                                             this);
    else versionHistory_->refresh();
    if (auto* release = versionHistory_->findChild<QPushButton*>("versionRelease")) release->setEnabled(!parked_);
    versionHistory_->open();
}

// Shows `build` as a document of its own, on the tab that is open.
void MainWindow::showDocument(nlohmann::json build) {
    auto* tabs = findChild<QTabWidget*>("editTabs");
    const int tab = tabs ? tabs->currentIndex() : 0;
    setBuild(std::move(build));
    if (tabs) tabs->setCurrentIndex(tab);
}

bool MainWindow::viewVersion(int index) {
    if (!loaded_) return false;
    auto build = tob::versionBuild(versions(), index);
    if (!build) return false;
    commitEdit();
    const QString name = QString::fromStdString(tob::versionList(versions())[index].name).simplified();
    if (viewsInItsSeason(*build, name)) return showVersions(), false;
    if (parked_) {   // from one version to another: the build waits on
        if (parked_->index == index) return true;
        parked_->index = index;
        parked_->version = name;
    } else {
        parked_ = std::make_unique<Parked>();
        *parked_ = {.build = build_, .saved = saved_, .versions = versions_, .savedVersions = savedVersions_, .undo = std::move(undo_), .redo = std::move(redo_),
                    .path = buildPath_, .version = name, .index = index, .dirty = dirty_};
        writeAutosave();   // the build that waits
    }
    showVersions();
    buildPath_.clear();
    if (readOnly_) readOnly_->setActive(false);   // another one's tabs are filled the same way
    showDocument(std::move(*build));
    showVersionBar();
    return true;
}

// Back to the build that waits; true when it is on screen.
bool MainWindow::leaveVersion() {
    if (!parked_) return true;
    commitEdit();
    buildPath_ = parked_->path;
    if (readOnly_) readOnly_->setActive(false);   // before the tabs are filled: they set their buttons themselves
    showDocument(parked_->build);
    const std::unique_ptr<Parked> was = std::move(parked_);
    saved_ = was->saved;
    versions_ = was->versions;
    savedVersions_ = was->savedVersions;
    undo_ = std::move(was->undo);
    redo_ = std::move(was->redo);
    setDirty(was->dirty);
    writeAutosave();
    updateHistoryActions();
    showVersionBar();
    return true;
}

void MainWindow::copyVersion() {
    if (!parked_) return;
    commitEdit();
    const nlohmann::json version = build_;
    std::string name = parked_->version.toStdString();
    if (const auto loadouts = tob::loadoutNames(version); loadouts.size() > 1) name += ": " + loadouts[static_cast<std::size_t>(tob::activeLoadout(version))];
    if (!leaveVersion()) return;
    applyLoadoutChange(tob::addLoadoutFrom(build_, version, name));   // one Undo step
    statusBar()->showMessage(tr("Copied to the new loadout \"%1\"; what your inventories did not have was added to them").arg(QString::fromStdString(tob::loadoutNames(build_).back())), 15000);
}

void MainWindow::saveVersionFile() {
    if (!parked_) return;
    commitEdit();
    const auto browser = buildBrowser(true, this);
    static const QRegularExpression unfit(R"([\\/:*?"<>|\x00-\x1f])");
    const QString name = QString(parked_->version).replace(unfit, "_").left(80).trimmed();
    browser->setName(name.isEmpty() ? QString("new_build") : name);
    if (browser->exec() != QDialog::Accepted) return;
    const QString path = browser->chosen();
    // The player's own build file is where its versions are: never replaced by one of them.
    if (!parked_->path.isEmpty() && QFileInfo(path) == QFileInfo(parked_->path)) {
        QMessageBox::warning(this, tr("Save build"), tr("That is the file of the build this snapshot belongs to. Pick another name."));
        return;
    }
    const QByteArray text = QByteArray::fromStdString(names().withIds(build_).dump(1) + '\n');
    buildfiles::backUp(path, text, prefs::backups());
    if (QString why; !buildfiles::write(path, text, &why)) {
        QMessageBox::warning(this, tr("Save build"), tr("Could not write %1:\n%2").arg(buildfiles::shown(path), why));
        return;
    }
    addRecent(path);
    statusBar()->showMessage(tr("Saved as %1. File > Recent opens it.").arg(buildfiles::shown(path)), 15000);
}

bool MainWindow::continueFromVersion(int index) {
    auto build = tob::versionBuild(versions(), index);
    if (!build || !leaveVersion()) return false;
    const std::string from = seasondata::of(*build);
    std::optional<seasondata::Conversion> converted;
    if (seasons_.openIn(from) != season_) converted = convertHere(*build);
    const QString name = QString::fromStdString(tob::versionList(versions_)[index].name).simplified();
    applyLoadoutChange(*build);   // one Undo step
    if (converted) showConversion(*converted, from);
    statusBar()->showMessage(tr("The build is as \"%1\" was; Undo brings yours back").arg(name), 15000);
    return true;
}

void MainWindow::showVersionBar() {
    versionBar_->setVisible(parked_ != nullptr);
    releaseAction_->setEnabled(!parked_);
    gameImport_->setEnabled(!parked_ && season_ == seasons_.current);
    if (readOnly_ && parked_) readOnly_->setActive(true);
    if (parked_) versionText_->setText(parked_->version);
    setDirty(dirty_);   // the title
    showVersions();
}

QString MainWindow::documentName() const {
    if (!buildPath_.isEmpty()) return QFileInfo(buildPath_).fileName();
    return parked_ ? tr("Snapshot \"%1\"").arg(parked_->version) : tr("Untitled build");
}

// What the autosave keeps: the player's build, also while a version is on screen. Null when it has no unsaved change.
nlohmann::json MainWindow::unsavedBuild() {
    if (!parked_) return dirty_ ? fileBuild() : nlohmann::json();
    return parked_->dirty ? tob::withVersions(names().withIds(parked_->build), parked_->versions) : nlohmann::json();
}
QString MainWindow::currentPath() const { return parked_ ? parked_->path : buildPath_; }

void MainWindow::parkedMoved(const std::function<QString(const QString&)>& now) {
    if (parked_) parked_->path = now(parked_->path);
}
void MainWindow::parkedDeleted(const QString& path) {
    if (parked_ && !parked_->path.isEmpty() && buildfiles::isIn(parked_->path, path)) parked_->dirty = true;
}

// Copy share code: with every version, or the build alone.
void MainWindow::addShareCodes(QMenu* share) {
    auto copy = [this](bool withVersions) {
        if (!loaded_) return;
        const nlohmann::json build = sharedNow();   // with its DPS and ids now
        const int count = static_cast<int>(versions_.size());
        QString code = sharecode::encode(withVersions ? tob::withVersions(build, versions_) : build);
        const bool tooLong = withVersions && count > 0 && !sharecode::fits(code);
        if (tooLong) code = sharecode::encode(build);
        QGuiApplication::clipboard()->setText(code);
        statusBar()->showMessage(tooLong ? tr("The code would be too long with every snapshot: copied the build alone (%1 characters). Delete a snapshot to share the rest.").arg(code.size())
                                 : withVersions && count > 0 ? tr("Share code copied with %1 snapshots (%2 characters)").arg(count).arg(code.size())
                                                             : tr("Share code copied (%1 characters)").arg(code.size()),
                                 tooLong ? 15000 : 5000);
    };
    QAction* code = share->addAction(tr("Copy share code"));
    code->setObjectName("copyCode");
    code->setToolTip(tr("Copy this build as a share code (paste it in a chat; Import share code reads it back)"));
    connect(code, &QAction::triggered, this, [copy] { copy(true); });
    QAction* alone = share->addAction(tr("Copy share code without snapshots"));
    alone->setObjectName("copyCodeAlone");
    alone->setToolTip(tr("The build as it is now, without its snapshots"));
    connect(alone, &QAction::triggered, this, [copy] { copy(false); });
    connect(share, &QMenu::aboutToShow, this, [this, alone] { alone->setVisible(!versions_.empty()); });
}
