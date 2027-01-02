#pragma once

#include "CraftDialog.h"
#include "GearPicker.h"
#include "GearView.h"

#include <QDialog>

#include <map>
#include <set>
#include <vector>

#include <nlohmann/json.hpp>

class QPushButton;
class QStackedWidget;

// The Gear tab's "New item..." window (owner's mockup, 2027-01-02): first the kind, as three pictures. Crafted Item goes on to
// the slots, then that slot's bases (weapons: their types first); Vorax Crafting to the ten limbs; Legendary to all of them
// with the slots as filters. One click on an item hands it to the crafting window, whose Back returns here; each page is then
// as it was left.
class NewItemWizard : public QDialog {
    Q_OBJECT

public:
    using CardFor = GearPicker::CardFor;
    NewItemWizard(const CraftData& data, CardFor cardFor, QWidget* parent = nullptr);

    // The chosen item, ready for the Crafter: {"slot", "name", "craft": {kind, type, base | legendary}}.
    nlohmann::json item() const { return chosen_; }
    QString craftSlot() const;   // the Crafter's slot: "Helmet", "Amulet", "Ring", "Off Hand", "Main Hand", ...

    // Change base (CraftBase.cpp): only the page with the bases of `types` (or those limbs), on `type` with `base` framed.
    void showBases(const QStringList& types, const QString& type, const QString& base);

    // The same steps as clicking (self-test and screenshots), by their English names.
    static QStringList kindNames();   // "Crafted Item", "Vorax Crafting", "Legendary"
    bool chooseKind(const QString& kind);
    QStringList slotNames() const;
    bool chooseSlot(const QString& label);   // Crafted Item: that slot's page; Legendary: the filter, empty for all
    QStringList typeNames() const;   // the weapon types; Change base: whatever types it offers
    bool chooseType(const QString& type);
    bool chooseStat(const QString& stat);   // "STR", "DEX", "INT", or empty for all; false where there is no such filter
    QStringList itemNames() const;   // the items the page shows (after its filters and search)
    void searchItems(const QString& text);
    bool chooseItem(const QString& name);   // picks it: the window closes, as on a click
    bool goBack();   // false on the first page
    QWidget* page() const;   // the page showing now
    GearPicker* picker() const;   // the page's, when it has one

protected:
    void showEvent(QShowEvent* e) override;

private:
    enum Page { Kinds, Slots, WeaponTypes, Bases, Limbs, Legendaries };
    struct Slot {
        QString label;       // "Helmet", "Spirit Ring", "Weapon"
        QString craftSlot;   // the Crafter's slot
        QString picture;     // a well-known rare base of the slot
    };

    QWidget* picturePage(const std::vector<std::pair<QString, ItemTile*>>& tiles, int columns);
    void makeWeaponTypes();
    void fillLimbs(const QStringList& limbs, const QString& current = {});
    void fillLegendaries();
    void fillBases(const QStringList& types);
    QString slotOf(const QString& type) const;   // the slot's label for a gear type
    QStringList typesOf(const QString& slot) const;
    QString pictureOf(const QString& type);
    void open(Page page);
    Page before() const;
    void take(const nlohmann::json& item);

    const CraftData& data_;
    CardFor cardFor_;
    std::vector<Slot> slots_;
    QString baseSlot_;   // the slot the base page is filled for
    bool changing_ = false;   // showBases
    nlohmann::json chosen_;
    std::map<QString, QString> pictures_;   // pictureOf, by type
    std::set<qint64> picturesUsed_;

    QStackedWidget* pages_;
    QWidget* limbPage_;
    QStringList limbs_;   // as limbPage_ shows them
    GearPicker* bases_;
    GearPicker* legendaries_;
    ItemCardPopup* popup_;
    QPushButton* back_;
};
