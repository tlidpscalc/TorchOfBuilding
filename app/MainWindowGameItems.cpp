// "Import from Game" (owner, 2026-12-06): while the app is open it reads the game's log for price checks and keeps
// each price-checked item for this run only (never in the build, gone when the app closes); "Import from game..." on the
// Gear tab, a Hero Memory inventory and the Slates tab shows that tab's to add to its inventory.
#include "Lang.h"
#include "MainWindow.h"

#include "CheckColour.h"
#include "Editors.h"
#include "GameItemsDialog.h"
#include "FollowerEditor.h"
#include "GameLogWatcher.h"
#include "NetherrealmPage.h"
#include "HeroEditor.h"
#include "Preferences.h"
#include "PriceCheck.h"
#include "SlateEditor.h"
#include "Wording.h"

#include <QDateTime>
#include <QMessageBox>
#include <QDir>
#include <QStatusBar>
#include <QTimeZone>

// The game shows the current season's items and maps, which an older season's data would read wrongly.
bool MainWindow::readsGameLog() const { return prefs::watchGameLog() && season_ == seasons_.current; }

QString MainWindow::pastSeason() const {
    return tr("The game is in %1 now: convert this build to %1 to read from it.").arg(QString::fromStdString(seasons_.current));
}

void MainWindow::setUpGameItems() {
    if (season_ != seasons_.current) {
        gameImport_->setEnabled(false);
        gameImport_->setToolTip(pastSeason());
    }
    gameItems_ = new std::vector<PriceCheckedItem>;
    gameLog_ = new GameLogWatcher([this] { return gameLogPath(false); }, readsGameLog(), this);
    connect(gameLog_, &GameLogWatcher::priceChecked, this, &MainWindow::priceChecked);
    auto showMap = [this] {
        if (gameLog_->map()) netherrealm_->mapEntered(*gameLog_->map(), gameLog_->onMap());
    };
    connect(gameLog_, &GameLogWatcher::areaEntered, this, showMap);
    connect(gameLog_, &GameLogWatcher::loginsRead, this, [this] { netherrealm_->loginsRead(gameLog_->logins()); });
    netherrealm_->logState = [this]() -> QString {
        if (season_ != seasons_.current) return pastSeason();
        if (!prefs::watchGameLog()) return tr("Reading the game's log is off (Settings, General)");
        return gameLogPath(false).isEmpty() ? tr("Game folder not set (Settings, General)") : QString();
    };
    showMap();   // a map entered before the app opened
    connect(gearEditor_, &GearEditor::importFromGame, this, [this] { openGameItems(gamelog::CheckKind::Gear); });
    connect(heroEditor_, &HeroEditor::importFromGame, this, [this] { openGameItems(gamelog::CheckKind::Memory); });
    connect(slateEditor_, &SlateEditor::importFromGame, this, [this] { openGameItems(gamelog::CheckKind::Slate); });
    connect(followerEditor_, &FollowerEditor::importFromGame, this, [this] { openGameItems(gamelog::CheckKind::Tartarus); });
}

namespace {

QString tabOf(gamelog::CheckKind kind) {
    return kind == gamelog::CheckKind::Memory ? "Hero" : kind == gamelog::CheckKind::Slate ? "Slates"
         : kind == gamelog::CheckKind::Tartarus ? "Follower" : "Gear";
}

}  // namespace

// The item a price check makes for its tab, and what to check on it.
nlohmann::json MainWindow::gameItemOf(const gamelog::PriceCheck& check, QStringList& notes) {
    std::vector<std::string> found;
    nlohmann::json item;
    try {
        switch (gamelog::kindOf(check)) {
        case gamelog::CheckKind::Memory: item = gamelog::importMemoryCheck(check, craftData_, found); break;
        case gamelog::CheckKind::Slate: item = gamelog::importSlateCheck(check, craftData_, found); break;
        case gamelog::CheckKind::Tartarus: item = gamelog::importTartarusCheck(check, craftData_, found); break;
        case gamelog::CheckKind::Gear: {
            gamelog::Imported imported = gamelog::importPriceCheck(check, craftData_);
            found = imported.notes;
            if (imported.craft.is_object()) item = gearEditor_->itemFromCraft(imported.slot, imported.craft, imported.energy);
            break;
        }
        }
    } catch (const std::exception& e) {   // a search the reader does not expect must not take the app down
        found = {std::string("Could not read this price check (") + e.what() + ")"};
        item = nullptr;
    }
    for (const std::string& n : found) notes << wording::capital(QString::fromStdString(n));
    return item;
}

const std::vector<PriceCheckedItem>& MainWindow::gameItems() const {
    static const std::vector<PriceCheckedItem> none;
    return gameItems_ ? *gameItems_ : none;
}

void MainWindow::priceChecked(const gamelog::PriceCheck& check) {
    if (!gameItems_ || !gearEditor_) return;
    PriceCheckedItem entry;
    entry.kind = gamelog::kindOf(check);
    // The log's clock is UTC ("2026.12.06-14.08.22"); the list shows the player's.
    QDateTime when = QDateTime::fromString(QString::fromStdString(check.time), "yyyy.MM.dd-HH.mm.ss");
    when.setTimeZone(QTimeZone::UTC);
    entry.time = when.isValid() ? when.toLocalTime().toString("HH:mm") : QString();
    entry.item = gameItemOf(check, entry.notes);
    entry.check = check;
    // The panel searched again with nothing changed, or with more rows ticked (its own search on opening, then the
    // player's): the same item, kept once (as the newest).
    if (!gameItems_->empty() && !gameItems_->back().added && !entry.item.is_null() &&
        (gameItems_->back().item == entry.item || check.refines(gameItems_->back().check)))
        gameItems_->pop_back();
    gameItems_->push_back(std::move(entry));
    const PriceCheckedItem& added = gameItems_->back();
    statusBar()->showMessage(added.item.is_null() ? tr("Price check read from the game's log, but the item could not be read")
                                                  : tr("Price-checked in game: %1 (%2 tab, Import from Game)")
                                                        .arg(lang::name(slateShown(QString::fromStdString(added.item.value("name", "")))), tr(tabOf(added.kind).toUtf8())),
                             8000);
    if (gameItemsDialog_) gameItemsDialog_->refresh();
}

GameItemsShelf MainWindow::gameItemsShelf(gamelog::CheckKind kind) {
    GameItemsShelf shelf;
    shelf.kind = kind;
    shelf.addText = tr("Add to inventory");
    switch (kind) {
    case gamelog::CheckKind::Gear:
        shelf.what = tr("items");
        shelf.fillTile = [this](ItemTile* t, long long id, const nlohmann::json& item) { gearEditor_->fillTile(t, id, item); };
        shelf.card = [this](const nlohmann::json& item) { return gearEditor_->cardForItem(item); };
        break;
    case gamelog::CheckKind::Memory:
        shelf.what = tr("Hero Memories");
        shelf.fillTile = [this](ItemTile* t, long long id, const nlohmann::json& m) { heroEditor_->fillTile(t, id, m); };
        shelf.showCard = [this](const nlohmann::json& m, const QStringList& notes, const QRect& at) { heroEditor_->showCardFor(m, notes, at); };
        shelf.hideCard = [this] { heroEditor_->hideCard(); };
        break;
    case gamelog::CheckKind::Slate:
        shelf.what = tr("slates");
        shelf.fillTile = [this](ItemTile* t, long long id, const nlohmann::json& s) { slateEditor_->fillTile(t, id, s); };
        shelf.card = [this](const nlohmann::json& s) { return slateEditor_->cardFor(s); };
        break;
    case gamelog::CheckKind::Tartarus:
        shelf.what = tr("followers and Tartarus skills");
        shelf.single = true;
        shelf.addText = tr("Equip");
        shelf.fillTile = [this](ItemTile* t, long long id, const nlohmann::json& e) { followerEditor_->fillTile(t, id, e); };
        shelf.showCard = [this](const nlohmann::json& e, const QStringList& notes, const QRect& at) { followerEditor_->showSkillCardFor(e, notes, at); };
        shelf.hideCard = [this] { followerEditor_->hideSkillCard(); };
        break;
    }
    return shelf;
}

void MainWindow::openGameItems(gamelog::CheckKind kind) {
    if (!gameItems_) return;
    if (season_ != seasons_.current) return void(QMessageBox::information(this, tr("Import from Game"), pastSeason()));
    gameLog_->poll();   // a check made just now
    auto logState = [this]() -> QString {
        if (!prefs::watchGameLog())
            return "<span style='color:" + checkcolour::name() + "'>" + tr("Reading price checks from the game's log is off (Settings, General).") + "</span>";
        const QString path = gameLogPath(false);
        if (path.isEmpty())
            return "<span style='color:" + checkcolour::name() + "'>" + tr("Game folder not set: set it so the app can read your price checks.") + "</span>";
        return {};
    };
    GameItemsDialog dialog(*gameItems_, gameItemsShelf(kind), logState, [this] {
        if (prefs::watchGameLog()) return void(chooseGameFolder());
        prefs::setWatchGameLog(true);
        gameLog_->setWatching(true);
    }, this);
    gameItemsDialog_ = &dialog;
    const bool accepted = dialog.exec() == QDialog::Accepted;
    gameItemsDialog_ = nullptr;
    if (accepted) addGameItems(dialog.picked());
}

int MainWindow::addGameItems(const std::vector<int>& indexes) {
    if (!gameItems_ || !gearEditor_) return 0;
    std::map<gamelog::CheckKind, std::vector<nlohmann::json>> items;
    std::map<gamelog::CheckKind, QStringList> checks;
    for (int i : indexes) {
        if (i < 0 || i >= static_cast<int>(gameItems_->size())) continue;
        PriceCheckedItem& entry = (*gameItems_)[static_cast<std::size_t>(i)];
        if (entry.item.is_null()) continue;
        items[entry.kind].push_back(entry.item);
        for (const QString& n : entry.notes) checks[entry.kind] << QString::fromStdString(entry.item.value("name", "")) + ": " + n;
        entry.added = entry.kind != gamelog::CheckKind::Tartarus || items[entry.kind].size() == 1;
    }
    if (items.empty()) return 0;
    if (parked_) return sayReadOnly(), 0;
    commitEdit();   // an edit still waiting for its pause is its own step
    int added = 0;
    if (items.contains(gamelog::CheckKind::Tartarus)) {   // a follower's skill: equipped in the open slot
        const QString why = followerEditor_->importSkill(items[gamelog::CheckKind::Tartarus].front());
        if (why.isEmpty()) ++added;
        else if (!qEnvironmentVariableIsSet("TOB_UITEST")) QMessageBox::information(this, tr("Import from game"), why);
        if (!why.isEmpty()) {
            statusBar()->showMessage(tr("Not equipped: %1").arg(why), 8000);
            for (int i : indexes)
                if (i >= 0 && i < static_cast<int>(gameItems_->size()) && (*gameItems_)[static_cast<std::size_t>(i)].kind == gamelog::CheckKind::Tartarus)
                    (*gameItems_)[static_cast<std::size_t>(i)].added = false;
        }
        items.erase(gamelog::CheckKind::Tartarus);
    }
    for (const auto& [kind, list] : items)
        added += kind == gamelog::CheckKind::Memory ? heroEditor_->addToInventory(list)
                 : kind == gamelog::CheckKind::Slate ? slateEditor_->addToInventory(list)
                                                     : gearEditor_->addToInventory(list);
    commitEdit();   // the added items are one step
    for (const auto& [kind, list] : checks)
        if (!list.isEmpty()) showImportChecks(tabOf(kind), list);
    statusBar()->showMessage(added == 1 ? tr("Added 1 item to the inventory") : tr("Added %1 items to the inventory").arg(added), 5000);
    return added;
}
