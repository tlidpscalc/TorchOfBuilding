#include "CaptureCopies.h"
#include "CrashLog.h"
#include "Editors.h"
#include "Lang.h"
#include "LinkHandler.h"
#include "MainWindow.h"
#include "NewItemWizard.h"
#include "Preferences.h"
#include "window_check.h"

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QIcon>
#include <QMenu>
#include <QPushButton>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

int main(int argc, char* argv[]) {
    // Named before the application exists: its size on screen is a setting, and Qt takes that only at the start.
    QCoreApplication::setOrganizationName("TorchOfBuilding");
    QCoreApplication::setApplicationName("TorchOfBuilding");
    linkhandler::useDevSettings();
    crashlog::install();
    crashlog::crashIfAsked();   // Dev: TOB_CRASH
#ifdef Q_OS_LINUX
    // Through X11 also on a Wayland desktop (it has one for older programs): Wayland lets no window choose its place, and
    // the hover cards and pickers are windows that do.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM") && !qEnvironmentVariableIsEmpty("DISPLAY")) qputenv("QT_QPA_PLATFORM", "xcb");
#endif
    prefs::applyScale();
    QApplication app(argc, argv);
    prefs::readDecimalPoints();
    prefs::fitWindowsToScreen();
    capturecopies::apply();
    lang::start();
    QIcon icon;
    for (int size : {16, 24, 32, 48, 64, 128, 256}) icon.addFile(QString(":/icon/TorchOfBuilding_%1.png").arg(size));
    QApplication::setWindowIcon(icon);
    if (linkhandler::beforeWindow()) return 0;   // a link handed to the open window
    MainWindow w;
    // The dev hooks' screenshots and checks are made at one size.
    const auto dev = [](const char* name) { return !qEnvironmentVariableIsEmpty(name); };
    if (dev("TOB_SHOT") || dev("TOB_UITEST") || dev("TOB_SHOT_SIZE")) w.resize(1280, 800);
    else prefs::placeWindow(w);
    // Dev: TOB_SHOT_SIZE=<width>x<height> for screenshots of a bigger window.
    if (const QStringList size = qEnvironmentVariable("TOB_SHOT_SIZE").split('x'); size.size() == 2)
        w.resize(size[0].toInt(), size[1].toInt());
    w.show();
    // Dev: TOB_CLOSE_AFTER_MS=<ms> closes the window as its X button does, to check the app then exits (a closed app
    // was once left running with no window, 2026-10-31). TOB_CLOSE_GEAR=1 first hovers the Gear tab's items.
    if (const int ms = qEnvironmentVariableIntValue("TOB_CLOSE_AFTER_MS"); ms > 0)
        QTimer::singleShot(ms, &w, [&w] {
            if (qEnvironmentVariableIsSet("TOB_CLOSE_GEAR"))
                if (auto* gear = w.findChild<GearEditor*>()) {
                    for (QTabWidget* tabs : w.findChildren<QTabWidget*>())
                        for (int i = 0; i < tabs->count(); ++i)
                            if (tabs->tabBar()->tabData(i).toString() == "gear") tabs->setCurrentIndex(i);
                    for (ItemTile* tile : gear->findChildren<ItemTile*>()) {
                        emit tile->hovered();
                        QApplication::processEvents();
                    }
                }
            w.close();
        });
    // Dev: TOB_SHOT=<folder> saves the window once per results tab (Sheet with its first stats opened), then quits.
    if (const QString dir = qEnvironmentVariable("TOB_SHOT"); !dir.isEmpty()) {
        QTimer::singleShot(1500, &w, [&w, dir] {
            // TOB_SHOT_EDIT=<tab> shows that editing tab (Talents, Gear, ...) beside the results.
            if (const QString edit = qEnvironmentVariable("TOB_SHOT_EDIT"); !edit.isEmpty())
                for (QTabWidget* tabs : w.findChildren<QTabWidget*>())
                    if (tabs->objectName() == "editTabs")
                        for (int i = 0; i < tabs->count(); ++i)
                            if (tabs->tabBar()->tabData(i).toString() == edit.toLower()) tabs->setCurrentIndex(i);
            // On the Gear tab, also the hover cards of the first worn and the first inventory items.
            if (qEnvironmentVariable("TOB_SHOT_EDIT") == "Gear")
                if (auto* gear = w.findChild<GearEditor*>()) {
                    // Each card twice: as usual (gear_card_N) and in the Details view (gear_details_N).
                    int shot = 0;
                    auto* popup = gear->findChild<ItemCardPopup*>();
                    const bool details = popup && popup->details();
                    for (ItemTile* tile : gear->findChildren<ItemTile*>()) {
                        if (tile->id() <= 0 || !popup) continue;
                        ++shot;
                        for (const bool on : {false, true}) {
                            popup->setDetails(on);
                            emit tile->hovered();
                            QApplication::processEvents();
                            if (popup->isVisible())
                                popup->grab().save(QDir(dir).filePath(QString(on ? "gear_details_%1.png" : "gear_card_%1.png").arg(shot)));
                        }
                        if (shot >= 12) break;
                    }
                    if (popup) popup->setDetails(details);
                    // The New item wizard: its slots (wizard_1), INT Helmet's rare bases (wizard_2) and a base's card
                    // (wizard_card).
                    NewItemWizard wizard(gear->craftData(), [gear](const nlohmann::json& item) { return gear->cardForItem(item); });
                    wizard.show();
                    QApplication::processEvents();
                    wizard.grab().save(QDir(dir).filePath("wizard_1.png"));
                    wizard.chooseSlot("Helmet");
                    wizard.chooseType("INT Helmet");
                    wizard.chooseRarity("Rare");
                    QApplication::processEvents();
                    wizard.grab().save(QDir(dir).filePath("wizard_2.png"));
                    for (ItemTile* tile : wizard.findChildren<ItemTile*>())
                        if (tile->isVisible() && tile->toolTip() == wizard.itemNames().value(0)) {
                            emit tile->hovered();
                            QApplication::processEvents();
                            if (auto* card = wizard.findChild<ItemCardPopup*>(); card && card->isVisible())
                                card->grab().save(QDir(dir).filePath("wizard_card.png"));
                        }
                    wizard.chooseSlot("Weapon");
                    wizard.chooseHand("One-Handed");
                    wizard.chooseType("Wand");
                    wizard.chooseRarity("Legendary");
                    QApplication::processEvents();
                    wizard.grab().save(QDir(dir).filePath("wizard_3.png"));
                    // The Crafter's board on a Headless Cleric Wand with a few affixes (crafter_1), on its Ultimate tab.
                    wizard.chooseRarity("Rare");
                    wizard.chooseItem("Headless Cleric Wand");
                    CraftDialog craft(gear->craftData(), wizard.craftSlot(), wizard.item());
                    craft.resize(1280, 860);
                    craft.show();
                    for (const auto& [slot, start] : {std::pair{0, "+(28-180) Max Mana"}, std::pair{3, "+("}})
                        for (const auto& p : craft.possibleAffixes(slot))
                            if (p.enabled && p.text.startsWith(start)) {
                                craft.setAffix(slot, p.family);
                                break;
                            }
                    craft.selectSlot(1);
                    QApplication::processEvents();
                    craft.grab().save(QDir(dir).filePath("crafter_1.png"));
                    craft.selectSlot(0);   // a filled slot: its roll under the tabs (crafter_3)
                    QApplication::processEvents();
                    craft.grab().save(QDir(dir).filePath("crafter_3.png"));
                    // A Vorax chest's Organ Grafts tab, Silent Avowal chosen (crafter_4).
                    CraftDialog limb(gear->craftData(), "Chest",
                                     {{"slot", "Chest"}, {"craft", {{"kind", "vorax"}, {"type", "Vorax Limb: Chest"}, {"ilvl", 100}}}});
                    limb.resize(1280, 860);
                    limb.show();
                    limb.selectSlot(0);
                    limb.setPickerTab(3);
                    limb.chooseOrgan("Silent Avowal");
                    QApplication::processEvents();
                    limb.grab().save(QDir(dir).filePath("crafter_4.png"));
                    limb.hide();
                    // The picture's hover card (crafter_card).
                    craft.setCardMaker([gear](const nlohmann::json& item) { return gear->cardForItem(item); });
                    craft.showPreview();
                    QApplication::processEvents();
                    if (craft.preview()->isVisible()) craft.preview()->grab().save(QDir(dir).filePath("crafter_card.png"));
                    craft.preview()->hide();
                    // A legendary's board (crafter_2): Malign Embrace, its third line chosen.
                    wizard.chooseSlot("Helmet");
                    wizard.chooseType("INT Helmet");
                    wizard.chooseRarity("Legendary");
                    wizard.chooseItem("Malign Embrace");
                    CraftDialog legendary(gear->craftData(), wizard.craftSlot(), wizard.item());
                    legendary.resize(1100, 800);
                    legendary.show();
                    legendary.selectLegendaryLine(3);
                    QApplication::processEvents();
                    legendary.grab().save(QDir(dir).filePath("crafter_2.png"));
                }
            // On the Talents tab, also each Talent Page on its own.
            if (qEnvironmentVariable("TOB_SHOT_EDIT") == "Talents") {
                // The page list's buttons: checkable, one at a time, 230 x 58 (TalentEditor), top to bottom.
                std::vector<QPushButton*> pages;
                for (QPushButton* b : w.findChildren<QPushButton*>())
                    if (b->isCheckable() && b->autoExclusive() && b->width() == 230 && b->height() == 58) pages.push_back(b);
                std::sort(pages.begin(), pages.end(), [](QPushButton* a, QPushButton* b) { return a->y() < b->y(); });
                for (std::size_t i = 0; i < pages.size(); ++i) {
                    pages[i]->click();
                    QApplication::processEvents();
                    w.grab().save(QDir(dir).filePath(QString("talents_%1.png").arg(i + 1)));
                }
            }
            for (QTabWidget* tabs : w.findChildren<QTabWidget*>()) {
                if (tabs->objectName() != "resultTabs") continue;
                for (int i = 0; i < tabs->count(); ++i) {
                    tabs->setCurrentIndex(i);
                    // TOB_SHOT_SHEET=1 shows the Sheet's Defense tab, 2 its Area tab.
                    if (auto* parts = tabs->currentWidget()->findChild<QTabBar*>("sheetParts")) parts->setCurrentIndex(qEnvironmentVariableIntValue("TOB_SHOT_SHEET"));
                    // TOB_SHOT_GROUP=<name> opens that Sheet group's stats instead and scrolls to it.
                    const QString group = qEnvironmentVariable("TOB_SHOT_GROUP");
                    if (auto* tree = tabs->currentWidget()->findChild<QTreeWidget*>(); tree && i == 1)   // the Sheet
                        for (int g = group.isEmpty() ? 1 : 0; g < tree->topLevelItemCount() && (!group.isEmpty() || g < 2); ++g) {
                            QTreeWidgetItem* top = tree->topLevelItem(g);
                            if (!group.isEmpty() && top->text(0) != group) continue;
                            for (int c = 0; c < top->childCount() && (c < 1 || !group.isEmpty()); ++c) {
                                QTreeWidgetItem* stat = top->child(c);
                                stat->setExpanded(true);
                                for (int k = 0; k < stat->childCount() && k < 2; ++k) stat->child(k)->setExpanded(true);
                            }
                            if (!group.isEmpty()) tree->scrollToItem(top, QAbstractItemView::PositionAtTop);
                        }
                    QApplication::processEvents();
                    w.grab().save(QDir(dir).filePath(QString("tab_%1.png").arg(tabs->tabText(i))));
                }
            }
            // The toolbar's drop-downs, each menu on its own.
            for (QToolButton* button : w.findChildren<QToolButton*>())
                if (QMenu* menu = button->menu()) {
                    menu->ensurePolished();
                    menu->adjustSize();
                    menu->grab().save(QDir(dir).filePath(QString("menu_%1.png").arg(button->text().remove('/').simplified())));
                }
            if (!qEnvironmentVariableIsSet("TOB_SHOT_IMPORT")) {
                QApplication::quit();
                return;
            }
            // Dev: TOB_SHOT_IMPORT=1 also saves the "Import from game..." dialog, imports the ticked parts (the settings'
            // game folder) and saves the summary and each editing tab with its banner.
            auto* poll = new QTimer(&w);
            auto step = std::make_shared<int>(0);
            QObject::connect(poll, &QTimer::timeout, &w, [&w, dir, poll, step] {
                auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (!dialog) return;
                dialog->grab().save(QDir(dir).filePath(*step == 0 ? "import_dialog.png" : "import_result.png"));
                dialog->accept();
                if (++*step < 2) return;
                poll->stop();
                QTimer::singleShot(500, &w, [&w, dir] {
                    for (QTabWidget* tabs : w.findChildren<QTabWidget*>()) {
                        if (tabs->objectName() != "editTabs") continue;
                        for (int i = 0; i < tabs->count(); ++i) {
                            tabs->setCurrentIndex(i);
                            QApplication::processEvents();
                            w.grab().save(QDir(dir).filePath(QString("imported_%1.png").arg(tabs->tabText(i))));
                        }
                    }
                    QCoreApplication::exit(0);   // not quit(): closing would ask about the unsaved import
                });
            });
            poll->start(300);
            for (QAction* action : w.findChildren<QAction*>())
                if (action->text() == "Import from game...") {
                    action->trigger();
                    break;
                }
        });
    }
    startWindowCheck(w);   // Dev: TOB_UITEST=<report file> (window_check.h)
    return QApplication::exec();
}
