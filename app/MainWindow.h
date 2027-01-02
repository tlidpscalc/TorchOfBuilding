#pragma once

#include "CraftDialog.h"
#include "ItemSeason.h"
#include "NameIds.h"
#include "SeasonData.h"
#include "Theme.h"
#include "Updater.h"
#include "tob/GameData.h"

#include <QElapsedTimer>
#include <QMainWindow>
#include <QString>
#include <QStringList>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>
#include <string>

#include <nlohmann/json.hpp>

class AreaPage;
class GearEditor;
class LoadoutBar;
class ReadOnlyGuard;
class NotesPage;
class HeroEditor;
class TalentEditor;
class ConfigPage;
class UpgradesPage;
class DummyPage;
class NetherrealmPage;
class QTabWidget;
class DefenceGlance;
class QPushButton;
class SlateEditor;
class PactEditor;
class FollowerEditor;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QAction;
class QMenu;
class QPlainTextEdit;
class QTextBrowser;
class StatRows;
class QTreeWidget;
class QTimer;
class SkillsEditor;
class SummaryPage;
class GameLogWatcher;
class GameItemsDialog;
class QDir;
struct PriceCheckedItem;
struct GameItemsShelf;
namespace gamelog { struct PriceCheck; enum class CheckKind; }
// Not included here: every MainWindow*.cpp and window check would be rebuilt with each edit of the engine's result and
// build structs. A file that reads them includes tob/Build.h, tob/SkillDps.h or tob/Defence.h itself.
namespace tob { struct BuildState; struct Defences; struct FullDpsResult; struct SkillDpsResult; }

// Build planner window. The build JSON is the single source of truth: the editors (skills, gear,
// config) change it in place, the engine recalculates from it, and Save writes it back.
class BuildBrowser;
class SettingsDialog;
class VersionHistory;
class QToolBar;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    void showUpdateNotice(const updater::Release* newer);   // the button at the right of the menu bar; null hides it
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;
    // The window check: an import's checks on the tab named (Gear, Hero, ...), as the game import shows them.
    void showImportChecks(const QString& tab, const QStringList& checks);
    // The window check: an edit is waiting for the pause before its recalculation.
    bool recalculationWaits() const;
    const nlohmann::json& build() const { return build_; }   // the window check: the open build, and the data folder
    const QString& dataFolder() const { return dataDir_; }
    // Price checks read from the game's log while the app is open (MainWindowGameItems.cpp): the window check's hooks.
    GameLogWatcher* gameLogWatcher() const { return gameLog_; }
    const std::vector<PriceCheckedItem>& gameItems() const;
    // Adds the price-checked items at `indexes` to their tabs' inventories: one Undo step. How many were added.
    int addGameItems(const std::vector<int>& indexes);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void newBuild();
    void openBuild();
    // The app's own Open and Save windows (BuildBrowser.h, MainWindowBuilds.cpp).
    std::unique_ptr<BuildBrowser> buildBrowser(bool saving, QWidget* parent);
    bool browseBuilds(bool backups, QWidget* parent);   // Open, on the builds or their backups
    void buildMoved(const QString& from, const QString& to);
    void buildDeleted(const QString& path);
    enum class GamePart { Gear, Skills, Talents, Hero, Pacts, Slates };
    // "Import from game...": a dialog with a box per tab; the ticked parts are read from the game's log in one go.
    void openGameImport();
    // One part from the log's text into the build, without dialogs: what was imported (empty: nothing, and `failure`
    // says why) and the checks the player should make.
    struct PartImport {
        QStringList done, checks;
        QString failure;   // in English (an upload keeps it so), translated where shown
        QString detail;    // what follows it
    };
    PartImport importPart(GamePart part, const std::string& text);
    QString gameLogPath(bool ask);   // empty when not set (ask: let the owner pick the folder first)
    // The price-check reader and "Import from Game" (MainWindowGameItems.cpp).
    void setUpGameItems();
    bool readsGameLog() const;
    QString pastSeason() const;
    void priceChecked(const gamelog::PriceCheck& check);
    nlohmann::json gameItemOf(const gamelog::PriceCheck& check, QStringList& notes);
    GameItemsShelf gameItemsShelf(gamelog::CheckKind kind);
    void openGameItems(gamelog::CheckKind kind);
    bool chooseGameFolder();
    void openSettings();   // the Settings window (SettingsDialog.h); its parts of the window are in MainWindowSettings.cpp
    static void applyTheme(const QString& id, theme::Shape shape);
    void setAutosaveInterval();
    QSize sizeNeeded() const;   // the smallest the window goes with a bigger interface
    void restartApp();      // closes and starts again where it was (a new interface size)
    SettingsDialog* settings_ = nullptr;   // made the first time it opens
    // A text file shipped next to the exe (PATCH_NOTES.txt, README.txt), shown read-only.
    void showTextFile(const QString& file, const QString& title);
    QWidget* withBanner(QWidget* editor, GamePart part);
    void showImportBanner(GamePart part, const QStringList& checks);
    // The checks an import asks for stay on its tab, in an amber banner, until dismissed (testers missed the dialog),
    // and the tab's title is marked in amber meanwhile (owner, 2026-12-04).
    std::map<GamePart, QLabel*> importBanners_;
    std::map<GamePart, QWidget*> importPages_;   // each banner's page in the editing tabs
    void markImportTab(GamePart part, bool on);
    bool saveBuild();
    bool saveBuildAs();
    bool confirmDiscard();
    void loadBuildPath(const QString& path);
    QString startBuildPath() const;   // empty: a fresh one
    void openStartBuild();   // the build the window opens on: a fresh new one, the package's, or a dev hook's
    QString packageStartBuild() const;   // data/start_build.txt's build, empty when none
    // A build into the editors. A new document (open, new, reload) starts a fresh undo history and is clean; with
    // keepHistory (a game-log import) the build it replaces is one undo step.
    void setBuild(nlohmann::json build, bool keepHistory = false);
    // Loads a build into the editors and recalculates; committed_ becomes it. Leaves the undo history alone. `step`: an Undo
    // or Redo step, which reloads only the tabs that show a changed part, each keeping what is selected in it.
    void applyBuild(nlohmann::json build, bool step = false);
    friend void checkVersionFiles(MainWindow& w, const std::function<void(bool, const QString&)>& check);   // window_check_versions.cpp
    friend void checkAreaTab(MainWindow& w, const std::function<void(bool, const QString&)>& check);   // window_check_results.cpp
    friend void checkStepReloads(MainWindow& w, int half, const std::function<void(bool, const QString&)>& check, QStringList& lines);
    // Undo / Redo: whole-build snapshots. A click is a step; typing up to its pause (300 ms) is one.
    void commitEdit();
    void undoRedo(bool redo);
    void updateHistoryActions();
    // Recent builds (QSettings "recentBuilds") and the autosave of unsaved changes (see autosavePath).
    void addRecent(const QString& path);
    QString lastBuild() const;   // the newest of them that is still there, empty when none
    void fillRecentMenu();
    void writeAutosave();
    const nameids::Names& names();   // the data's names and ids (NameIds.h), read when first asked for
    // Gives what a season renamed its name now, and says so in the status bar.
    void updateNames(nlohmann::json& build);
    void removeAutosave();
    void offerRecovery(const nlohmann::json& autosave);
    void buildEdited();
    void heroChanged();   // the Hero tab changed the traits
    void setDirty(bool dirty);
    void rebuildConfigPanel();
    void calculateBuild();
    void showDefenceRows();
    void addAnalysisTabs(QTabWidget* tabs);   // Upgrades and Dummy
    // The Summary tab (SummaryPage.h): the first editing tab, the one a build opens on; its titles open their tabs.
    void addSummaryTab(QTabWidget* edits, const std::function<double(const nlohmann::json&)>& dps);
    void recalculate();
    void startRecalcTimer(bool clicked);
    void recalculatePending();   // what recalcTimer_ does when it fires, at once
    // Settings > Auto-update DPS (MainWindowAutoDps.cpp), on by default. Off, an edit is still its own Undo step and is
    // saved as ever, but the results wait for Recalculate (F5): dimmed, under a bar that says they are out of date.
    void startAutoDps();
    QWidget* makeStaleBar();       // above the results, shown while the setting is off
    void setAutoDps(bool on);
    void showStale(bool stale);    // the results are (or are no longer) of the build before its last edits
    void showStaleBar();
    void updateResults();          // the build as it is now, worked out at once
    void ensureResults();          // the same, only when an edit is not in the results yet
    bool autoDps_ = true, resultsStale_ = false;
    QWidget* staleBar_ = nullptr;
    QLabel* staleText_ = nullptr;
    QPushButton* recalcButton_ = nullptr;
    // Build Loadouts (LoadoutBar.h): the bar above the results panel, its shortcuts, and a switch or an edit of the
    // loadouts applied as one Undo step.
    QWidget* withLoadouts(QWidget* results);
    void applyLoadoutChange(const nlohmann::json& build);
    // Build versions (MainWindowVersions.cpp, VersionsDialog.h): kept beside the build, never in it. While one is looked at
    // it is the open document and the player's own build waits in parked_ with its file, its Undo steps and its versions.
    void addVersionsMenu(QMenu* menu);
    void addShareCodes(QMenu* share);
    void releaseVersion();
    void openVersionHistory();
    bool viewVersion(int index);
    void copyVersion();       // the one on screen, as a new loadout of the build that waits
    void saveVersionFile();   // or as a build file of its own
    bool leaveVersion();                 // back to the player's build; false when they would rather stay
    bool continueFromVersion(int index);
    void setVersions(nlohmann::json versions);
    void showVersionBar();
    void showDocument(nlohmann::json build);
    const nlohmann::json& currentBuild() const;   // the player's build and versions, also while a version is looked at
    const nlohmann::json& versions() const;
    QString currentPath() const;
    nlohmann::json unsavedBuild();
    nlohmann::json fileBuild();
    nlohmann::json sharedNow();          // the build as Copy share code and Share as link send it, without its versions
    bool changedSinceSave() const;
    bool changedSinceRelease();
    QString documentName() const;
    void parkedMoved(const std::function<QString(const QString&)>& now);
    void parkedDeleted(const QString& path);
    double tobDps(const nlohmann::json& build) const;   // NaN when it cannot be worked out
    struct Parked {   // the player's build while a version is looked at: all that makes it the open document
        nlohmann::json build, saved, versions, savedVersions;
        std::vector<nlohmann::json> undo, redo;
        QString path, version;   // its file, and the name of the version looked at
        int index = 0;
        bool dirty = false;
    };
    std::unique_ptr<Parked> parked_;
    // A version is read-only (owner, 2027-01-01): an edit is taken back at its pause; only its other loadouts may be looked at.
    bool onlyLooksAt(const nlohmann::json& build) const;
    void takeBackEdit();
    void guardSnapshots();
    void sayReadOnly();
    void showVersions();   // in the loadout drop-down
    ReadOnlyGuard* readOnly_ = nullptr;   // keeps its tabs from being edited
    QTimer* readOnlySaid_ = nullptr;
    QAction* gameImport_ = nullptr;
    nlohmann::json versions_ = nlohmann::json::array(), savedVersions_ = nlohmann::json::array();
    VersionHistory* versionHistory_ = nullptr;
    QAction* releaseAction_ = nullptr;
    QToolBar* versionBar_ = nullptr;
    QLabel* versionText_ = nullptr;
    // The Notes tab (NotesPage.h): beside the results, the notes of the editing tab that is open. Typing is one Undo
    // step per pause (notesTimer_), a formatting button one step of its own.
    void addNotesTab(QTabWidget* results, QTabWidget* edits);
    NotesPage* notes_ = nullptr;
    QTimer* notesTimer_ = nullptr;
    void showUnsupported();   // the affixes left out, from the note on Main
    // The Sheet and Calcs of the skill picked above them: the main skill, or a skill ticked "Full DPS".
    void showSkillDetails();
    void showSkillPickers();
    void showAreas(const tob::FullDpsResult& full, const tob::SkillDpsResult& main);
    void showSheet();
    void showCalcs();
    void showOpenResults();
    void clearDetails();
    void showDpsRows(const tob::SkillDpsResult& shown);
    // Feedback (MainWindowFeedback.cpp, Feedback.h): Help -> Report a bug, Settings -> Share builds, the first-start
    // question and the crash report offer; an opted-in upload of the build as it is (with an import's notes).
    void addFeedbackMenus(QMenu* help);
    void startFeedback(const nlohmann::json& autosave);   // the last run's unsaved build, null for none
    // After an import, `logText` (the log's last character) gives the in-game sheet to send along.
    void shareCurrentBuild(const QStringList& logNotes = {}, const std::string* logText = nullptr);
    double headlineDps_ = 0.0;   // the DPS panel's headline (Full DPS when shown), 0 with no main skill
    // Updates (MainWindowUpdate.cpp, Updater.h): Help -> Check for updates, a packaged copy's own checks
    // (on start and every hour), the button at the right of the menu bar while a newer version is out, and
    // the hand-over: the build as it is (unsaved edits too), its file and the open tabs are written aside, the window
    // closes without asking, and the new version reopens there.
    void addUpdateMenus(QMenu* help);
    void startUpdateCheck();
    updater::Window updateWindow();
    QAction* updateNotice_ = nullptr;
    bool closeForUpdate();
    nlohmann::json resumeNow();   // the build, its file and the open tabs, for the next start
    bool writeResume() { return writeResume(resumeNow()); }
    static bool writeResume(const nlohmann::json& resume);
    static QString resumePath();
    bool closeWith(const nlohmann::json& resume);
    // Seasons (MainWindowSeason.cpp, SeasonData.h): the window runs on the data of one, its build's. A build of another
    // restarts the app there; every place that opens a build asks opensInItsSeason first.
    void pickSeason();
    void addSeasonBar();
    void showSeasonBar(const nlohmann::json& build);
    bool opensInItsSeason(const nlohmann::json& build, const QString& path, bool unsaved, const QString& said);
    bool viewsInItsSeason(const nlohmann::json& build, const QString& name);
    bool startAgainWith(const nlohmann::json& resume);
    void convertSeason();
    struct Converted {
        std::string from;   // the season it was of
        seasondata::Conversion build;
        std::optional<itemseason::Changes> items;   // none: gear, memories and the like kept their lines
    };
    Converted convertHere(nlohmann::json& build, bool items);   // to the running season, from the one it says
    void showConversion(const Converted& c);
    friend void checkSeasonStarts(MainWindow& w, const std::function<void(bool, const QString&)>& check, QStringList& lines);   // window_check_season.cpp
    seasondata::Seasons seasons_;
    std::string season_;   // the running one
    QToolBar* seasonBar_ = nullptr;
    QLabel* seasonText_ = nullptr;
    friend void checkUpdates(QWidget& w, const std::function<void(bool, const QString&)>& check, QStringList& lines);
    bool resumeAfterUpdate();   // true when it reopened a build an update left
    // Where builds are saved and opened: the folder set in Settings > Builds, else Documents\TorchOfBuilding in a packaged copy (an update replaces
    // the app's own folder), data/builds otherwise.
    QString buildsFolder() const;
    bool closingForUpdate_ = false;
    // torchofbuilding:// links (MainWindowLinks.cpp, LinkHandler.h): Settings -> Open torchofbuilding:// links, links
    // handed over by a later start and the one this copy started with; each opens as a new, unsaved build.
    void startLinks();
    void openLink(const QString& link);
    friend void checkLinkScheme(QWidget& w, const std::function<void(bool, const QString&)>& check, QStringList& lines);

    tob::GameData data_;
    CraftData craftData_;
    std::unique_ptr<nameids::Names> names_;
    QString dataDir_;   // the running season's: its "json"; pictures and builds are in seasons_.root
    QString dataError_;   // why the game data could not be read, empty when it was
    QString buildPath_;
    nlohmann::json build_;
    bool loaded_ = false;
    bool dirty_ = false;
    bool updating_ = false;
    // The Config names the last recalculation read, and what it read each as (a value set or its own default; a
    // switch 1 when on): the Config tab shows only what the calculation reads, with the values it used.
    std::set<std::string> configReads_;
    std::map<std::string, double> configValues_;
    bool sheetStale_ = false, calcsStale_ = false;   // not filled since the last calculation
    QTabWidget* resultTabs_ = nullptr;
    std::vector<nlohmann::json> undo_, redo_;
    nlohmann::json committed_;   // the build as of the last undo step
    GameLogWatcher* gameLog_ = nullptr;
    std::vector<PriceCheckedItem>* gameItems_ = nullptr;   // this run's price-checked items, oldest first (never saved)
    GameItemsDialog* gameItemsDialog_ = nullptr;          // while "Import from Game" is open
    nlohmann::json saved_;       // the build as last opened or saved (undoing back to it is clean again)
    QAction* undoAction_ = nullptr;
    QAction* redoAction_ = nullptr;
    QMenu* recentMenu_ = nullptr;
    QTimer* autosaveTimer_ = nullptr;

    SkillsEditor* skillsEditor_ = nullptr;
    GearEditor* gearEditor_ = nullptr;
    HeroEditor* heroEditor_ = nullptr;
    TalentEditor* talentEditor_ = nullptr;
    SlateEditor* slateEditor_ = nullptr;
    PactEditor* pactEditor_ = nullptr;
    FollowerEditor* followerEditor_ = nullptr;
    SummaryPage* summary_ = nullptr;
    UpgradesPage* upgrades_ = nullptr;
    LoadoutBar* loadouts_ = nullptr;
    DummyPage* dummy_ = nullptr;
    NetherrealmPage* netherrealm_ = nullptr;
    DummyPage* advancedDummy_ = nullptr;   // the Advanced Dummy window's page, once opened
    void openAdvancedDummy();
    ConfigPage* configPage_ = nullptr;
    StatRows* output_;   // the DPS headline
    QWidget* makeDpsList();
    StatRows* dpsParts_ = nullptr;   // each Full DPS skill
    DefenceGlance* defences_ = nullptr;
    StatRows* defenceStats_ = nullptr;   // Armor, Evasion, resistances and Block under the orbs
    QPushButton* maxHitCrit_ = nullptr;   // its Max hit column: a hit that crits instead of a normal one
    std::unique_ptr<tob::Defences> shownDefences_;
    QTreeWidget* sheet_;    // character sheet: totals by group, each expanding to its sources
    QTreeWidget* calcs_;    // the calculation breakdown, one collapsible section per part
    // Above the Sheet and Calcs: which Full DPS skill they show (hidden with the main skill alone); kept in step.
    AreaPage* areaPage_ = nullptr;   // the Sheet's Area tab
    QComboBox* sheetSkill_ = nullptr;
    QComboBox* calcsSkill_ = nullptr;
    // The DPS panel: the headline and each Full DPS skill above, a picker, and the picked skill's rows under it.
    QComboBox* dpsSkill_ = nullptr;
    StatRows* dpsRows_ = nullptr;
    std::vector<std::pair<QString, tob::SkillDpsResult>> detailResults_;
    QTimer* recalcTimer_;
    std::function<bool()> lastInputClicked_;   // the last input was a finished click or drop (ClickWatch)
    qint64 recalcMs_ = 0;                      // how long the last edit's recalculation took, and when it ended
    QElapsedTimer sinceRecalc_;
    std::unique_ptr<tob::BuildState> state_;   // never null
};
