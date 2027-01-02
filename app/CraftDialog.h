#pragma once

#include <QDialog>
#include <QString>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <set>
#include <vector>

#include <nlohmann/json.hpp>

#include "GearView.h"

class BoardSlot;
class PickRow;
class PickList;
class TierBar;
class QCheckBox;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QTabBar;
class DpsStrip;
class ModDps;
class ModDpsLabel;
struct ModDpsAsk;
struct ModDpsPass;
struct ModDpsValue;
class CraftUndo;
class ValueSlider;
class QComboBox;
class QFormLayout;
class QGroupBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QHBoxLayout;
class QVBoxLayout;

// Game data the crafter draws from (data/json): gear_types.json, vorax.json, crafting.json, legendaries.json.
// Adds legendary_tiers.json's lower tiers to legendaries.json's fixed lines, as each line's "lower" (tier 2, 3 texts).
void addLegendaryTiers(nlohmann::json& legendaries, const nlohmann::json& tiers);
// A legendary line's text at a tier: 0 its corroded text, 1 its normal one, 2 and 3 its lower ones ("lower"); the
// normal text when the line has no such tier.
std::string legendaryLineText(const nlohmann::json& line, int tier);

// The lines a Vorax limb can graft from a legendary ({text, corroded, id}): its fixed ones, and each line it can roll, where
// that line sits. A rolled line has no id unless legendaries.json gives one ("pair_ids"); gamelog::graftsById finds the rest.
nlohmann::json graftableLines(const nlohmann::json& legendary);

// Which option of its group a saved random line of `legendary` holds ({group, index, option}, craft.legendary.choices): the
// one with its text, else its index (-1: none saved). Before 2026-12-26 there was no text, and each line of a two-line
// option (Imperial Iron Sentry's) counted as an option.
int savedOption(const nlohmann::json& legendary, const nlohmann::json& choice);
// Adds affix_tiers.json's rows (tools/scraper/affix_tiers.py: tli-dps-calc's tiers of crafted affixes that tlidb lacks, e.g.
// a Scepter's Intelligence T8-T12) to gear_types.json's prefixes and suffixes, by gear type. Rows with "crafted": false
// (the tiers past T7) stay off the crafting board's ranges and Tier: list.
void addAffixTiers(nlohmann::json& gearTypes, const nlohmann::json& tiers);

struct CraftData;
// A worn item's CraftDialog::lineSections, or null when it has no craft block or the Crafter does not give its lines
// back as saved (an item from elsewhere).
nlohmann::json craftLineSections(const CraftData& data, const nlohmann::json& item);

struct CraftData {
    nlohmann::json gearTypes;
    nlohmann::json vorax;
    nlohmann::json crafting;
    nlohmann::json legendaries;
    nlohmann::json prisms;   // prisms.json: Ethereal Prism pools
    nlohmann::json slates;   // slates.json: Divinity Slate talent pools
    nlohmann::json pactspirits;   // pactspirits.json: Pactspirit levels and nodes
    nlohmann::json fates;         // fates.json: Micro/Medium Fates, Kismets, Dual Kismets
    nlohmann::json followers;     // {"letters": followers.json, "mods": follower_mods.json (Tartarus skill pools)}
    nlohmann::json itemIds;       // item_ids.json: the game's item ids (scraper `ids`), for importing gear from the game log
    nlohmann::json affixStats;    // affix_stats.json: the stat ids each affix gives (scraper affix_stats.py), for price checks
};

// The crafter's slot for a gear type ("Scepter" -> "Main Hand", "Vorax Limb: Head" -> "Helmet"); empty when none fits.
QString craftSlotForType(const QString& type, const nlohmann::json& typeData);

// Settings > Crafting > Default roll (xhongi's wish, owner 2026-12-24): where a range's roll starts when a mod is newly
// picked, as a share of the way from its low to its high end; 100, the top, at first. Mods already on something keep
// their rolls, and a saved one with no roll of its own stays at the top.
namespace defaultroll {
int percent();                // 0 to 100
void setPercent(int percent);   // remembered between runs
}

// One modifier text with rolled ranges, "+(154–220) Max Life", and a value chosen for each range.
class RollEditor : public QWidget {
    Q_OBJECT

public:
    explicit RollEditor(QWidget* parent = nullptr);
    void setText(const QString& text);   // a new pick: at the default roll (the same text again keeps its rolls)
    void setText(const QString& text, const std::vector<double>& values);   // a saved one: missing values at the top
    QString text() const { return text_; }
    std::vector<double> values() const { return values_; }
    QString resolved() const;   // the text with each range replaced by its value
    QString ranged() const;     // each range as the game's Details view shows it: "+52(43-60) Intelligence"
    // What the line under the sliders shows, when it is not the resolved text (the Hero tab's base trait slot shows
    // its reduced value); refreshPreview() redraws it when what it depends on changes.
    void setPreviewFormat(std::function<QString(const QString& text, const std::vector<double>& values)> format) {
        format_ = std::move(format);
        refreshPreview();
    }
    void refreshPreview();
    void showInLanguage();   // the line under the sliders in the app's language (Lang.h); text() and resolved() stay English
    // What its mod's DPS adds, beside the line (ModDps); none until set, and none while it has no text.
    void setDps(const ModDpsValue& value);
    // `text` with each range at values' roll, or its top when there is none.
    static QString resolve(const QString& text, const std::vector<double>& values = {});
    // The rolls a new pick of `text` starts with, one per range; empty (every range at its top) at 100%.
    static std::vector<double> defaults(const QString& text);
    static std::vector<double> newRolls(const QString& text);   // the same with the tops written out, as a new pick is saved
    // Saved values as setText takes them: each inside its range, a missing one at the top.
    static std::vector<double> inRange(const QString& text, const std::vector<double>& values);

signals:
    void changed();

private:
    QString text_;
    std::vector<double> values_;
    QGridLayout* grid_;
    QLabel* preview_;
    ModDpsLabel* dps_;
    std::function<QString(const QString&, const std::vector<double>&)> format_;
};

// Builds one item the way the game does: a gear type and base, item level, up to 3 prefixes and 3
// suffixes from that type's pools (tier limited by item level, at most 2 Advanced and 2 Ultimate),
// base affixes, corrosion, Blending (belts), TOWER Sequence (weapons) and organ grafts (Vorax limbs);
// or a legendary with each rolled value set. The item keeps a "craft" block so it can be edited again,
// and "lines" with the resolved modifier text the engine reads.
class CraftDialog : public QDialog {
    Q_OBJECT

public:
    // cardOnly: never shown, only read for the item's hover card (cardRows, gearTypeName, requiredLevel), so its boards are
    // not drawn: they were most of the wait before a gear hover (2026-12-30).
    CraftDialog(const CraftData& data, const QString& slot, nlohmann::json item, QWidget* parent = nullptr, bool cardOnly = false);
    nlohmann::json item() const;
    // One {section, at} per line of item()'s "lines": implicit, legendary, choice, mutation, aember (a legendary's);
    // base (the base type's own lines), base_affix, prefix, suffix, graft (Vorax); blending, tower. `at` is the entry's
    // place in the craft block's list of that section, the base type's line for base.
    nlohmann::json lineSections() const;

    // The DPS strip under the board: the build's DPS with the item as edited worn in `slot`, against the build as it is,
    // updated as the item changes (debounced, worked out on a worker thread). Without one (the self-check's standalone
    // dialogs) the strip is not shown.
    struct DpsPreview {
        QString slot;          // "Ring 2"
        QString wornLabel;     // what the build has there now: "Worn now: Malign Embrace", "Ring 2 empty"
        nlohmann::json base;   // the build as it is
        std::function<nlohmann::json(const nlohmann::json& item)> with;   // the build with `item` in `slot` (window's thread)
        std::function<double(const nlohmann::json& build)> dps;           // the main window's DPS (worker threads)
    };
    void setDpsPreview(DpsPreview preview);
    struct DpsShown {
        bool visible = false;
        bool pending = true;   // a figure is still being worked out
        double base = 0.0, now = 0.0;
        QString text;          // the strip's text, as shown
    };
    DpsShown dpsShown() const;
    // Each mod's DPS (owner, 2026-12-10; app/CraftModDps.cpp), with setDpsPreview: on the item, what it adds on its own;
    // in a list, the change from picking it, with the item as it stands. Null without a preview.
    ModDps* modDps() const { return modDps_; }
    ModDpsValue slotDps(int slot) const;              // the board slot's, as shown
    ModDpsValue pickDps(const QString& start) const;  // the picker row's that starts so
    ModDpsValue legendaryLineDps(int index) const;
    // The window's own Undo / Redo (Ctrl+Z, Ctrl+Y): each edit one step, apart from the main window's history.
    CraftUndo* undoHistory() const { return undo_; }

    // The item's lines as its in-game card groups them, in the order of item()["lines"]: one row per modifier (a
    // "a | b" modifier is one row of two lines). kind: "base" (the base type's own lines), "implicit" (a legendary's),
    // "base_affix", "affix" (a prefix or suffix, with its tier after corrosion upgrades: -1 is "0+"), "blending",
    // "tower", "organ" (a Vorax limb's graft, "Silent Avowal:Absolve My Sin"), "legendary", "choice", "mutation", "aember".
    struct CardRow {
        QString text;
        QString kind;
        int tier = 0;
        bool corroded = false;
        QString ranged;        // the text with each roll's range after its value (the card's Details view)
        bool suffix = false;   // an "affix" row that is a suffix (else a prefix)
    };
    std::vector<CardRow> cardRows() const;
    QString gearTypeName() const;   // "INT Helmet", "Necklace", "Vorax Limb: Chest"
    int requiredLevel() const;      // the base's level requirement; 0 when tlidb has none (legendaries, Vorax)

    // The crafting board's slots: 0-2 the prefixes, 3-5 the suffixes. A slot's possible affixes as the game's list
    // shows them (all three libraries), with the range up to the highest craftable tier and why one is greyed.
    struct Possible {
        long long family = 0;
        QString text;      // "+(28-180) Max Mana"
        QString library;   // "Basic", "Advanced", "Ultimate"
        QString highest;   // "T1"
        bool enabled = true;
        QString whyShown;  // `why` in the app's language
        QString why;       // "The same type of affix already exists", "Unlocks at Item Lv. 100", ...
    };
    // With a tier ("3"), each affix at that tier (the board's "Tier:"); without, the game's own list.
    std::vector<Possible> possibleAffixes(int slot, const std::string& tier = {}) const;
    // As picking it in the list (0 empties the slot), at `tier` when it has it, else the best craftable one.
    bool setAffix(int slot, long long family, const std::string& tier = {});
    void searchBlends(const QString& text);      // the Blending Rituals' search box
    void selectSlot(int slot);                   // 0-5 affixes, 6 the TOWER Sequence, 7 the Blending, 8-9 base affixes
    QString affixRoll(bool suffix, int nth) const;   // the text, with its ranges, of the nth affix of that side as the craft block lists them; empty when none
    QString slotText(int slot) const;            // the slot's line, or "Empty affix"
    QStringList pickerLines() const;             // the picker's rows as shown now
    void pickLine(const QString& start);         // as clicking the picker row that starts so
    void setPickerTab(int index);
    int selectedSlot() const { return boardSlot_; }
    // A legendary's board: its lines in the game's order (the buttons' text), and picking one to edit.
    QStringList legendaryBoardLines() const;
    void selectLegendaryLine(int index);
    // A Vorax limb's Organ Grafts tab: its graftable legendaries (the search applied), and choosing one to see its lines.
    QStringList organNames() const;
    void chooseOrgan(const QString& legendary);
    void searchOrgans(const QString& text);
    QStringList organTabNames() const;   // its sub-tabs, a gear slot each
    void showOrganTab(int index);
    // Hovering the item's picture shows its card in the Details view, made by this (the Gear tab's cardForItem).
    void setCardMaker(std::function<ItemCard(const nlohmann::json&)> maker) { cardMaker_ = std::move(maker); }
    // New item's: a Back button, which ends exec() with kBack.
    static constexpr int kBack = 2;
    void addBack();
    void showPreview();   // as hovering the picture
    // Moves the item onto another base of its slot, of its gear type or another (CraftBase.cpp); what that type has no
    // affix for is left out, and returned. pickBase asks with the New item wizard's list.
    QStringList changeBase(const QString& type, const QString& base);
    QStringList baseTypes() const;   // the gear types (or limbs) it can change to
    ItemCardPopup* preview() const { return previewPopup_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct AffixRow {
        QComboBox* family;
        QComboBox* tier;
        QComboBox* upgrade;   // corrosion upgrade: 0, +1 or +2 tiers
        RollEditor* roll;
        QLabel* label;
    };

    const nlohmann::json* typeData() const;
    // The lists show the app's language and hold the English name, which is what these give.
    QString typeKey() const;
    QString legendaryKey() const;
    QString itemKey() const;          // the item's name: the legendary, the limb or the base
    bool advancedSequence() const;    // the TOWER Sequence picked is an Advanced one
    void fillCorrosion();
    void fillTypes();
    void typeChanged();
    void refreshAffixChoices();
    void refreshTiers(AffixRow& row);
    void updateRoll(AffixRow& row);
    void addBaseAffix(const QString& text, const std::vector<double>& values = {});
    void fillOrganLegendaries();
    void fillOrganTabs(const QStringList& slotNames);
    void buildOrganChooser(QVBoxLayout* pickColumn);
    void fillOrganLines();
    void fillOrganLine(int i);
    void fillLegendaryLines(const nlohmann::json& saved = {});
    void refreshLegendaryCorrosion();
    const nlohmann::json* legendaryData(const std::string& name) const;
    QString legendaryGearType(const std::string& name) const;
    QString organText(int i) const;
    void updateSummary();
    void loadCraft(const nlohmann::json& craft);
    nlohmann::json craftJson(bool keepEmptyRows = false) const;
    QStringList resolvedLines() const;
    std::vector<std::pair<QString, std::pair<std::string, int>>> resolvedParts() const;   // each line with its section

    const CraftData& data_;
    QString slot_;
    nlohmann::json item_;
    bool loading_ = false;
    const bool cardOnly_;
    std::set<long long> cardFamilies_;   // cardOnly_: the affixes the item has, the only ones its lists hold

    QComboBox* kind_;
    QComboBox* type_;
    QComboBox* base_;
    QComboBox* ilvl_;
    QComboBox* corrosion_;
    QComboBox* blending_;
    QComboBox* tower_;
    QComboBox* legendary_;
    QWidget* legendaryMutationBox_;
    QComboBox* legendaryMutation_;
    RollEditor* legendaryMutationRoll_;
    // Made from First Aember: up to 4 Aember (Corrosion) Base affixes kept through its Desecration; on First Aember
    // itself, the Aember Bases its Mutations added.
    QWidget* legendaryAemberBox_;
    std::vector<QComboBox*> aemberPick_;
    std::vector<RollEditor*> aemberRoll_;
    bool aemberAllowed() const;   // a Matchless Legendary Glove, or First Aember itself
    bool firstAember() const;     // the legendary is First Aember (not yet Desecrated)
    bool aemberDropsImplicit() const;
    QVBoxLayout* body_;
    QWidget* affixPage_;
    QWidget* legendaryPage_;
    QVBoxLayout* legendaryLines_;
    QWidget* organPage_;
    QComboBox* organLegendary_;   // both grafted lines come from this one legendary
    QComboBox* organLine_[2];
    QCheckBox* organCorroded_[2];
    RollEditor* organRoll_[2];
    // The affix slot each graft rolled on ("prefix:0" ... "suffix:2"); the card shows it there (owner, 2026-10-31).
    QComboBox* organSlot_[2];
    QLabel* summary_;
    std::vector<AffixRow> prefixes_;
    std::vector<AffixRow> suffixes_;
    std::vector<RollEditor*> baseAffixes_;
    std::vector<RollEditor*> legendaryImplicit_;
    std::vector<RollEditor*> legendaryRolls_;
    std::vector<QCheckBox*> legendaryCorroded_;
    // Per line, its tier picker (Tier 1 the normal line, 2 and 3 the lower ones; legendary_tiers.json), null when the
    // line has no lower tiers.
    std::vector<QComboBox*> legendaryTier_;
    int legendaryTier(std::size_t i) const;   // 1 unless a lower tier is picked
    nlohmann::json legendaryLineData_ = nlohmann::json::array();   // {text, corroded, lower} per line
    // "<You have a random ...>" lines: one pick per group from its list (and its Corroded list), with rolls.
    struct ChoiceRow {
        std::string group;
        QComboBox* pick;
        RollEditor* roll;
        QCheckBox* corroded;
        bool canCorrode;   // the group has a Corroded list
        int at = 0;        // fixed lines above it (legendaries.json random_at, the game's order)
        QListWidget* list = nullptr;   // the group's options, out of sight; picking one sets `pick`
        PickList* rows = nullptr;      // ... as shown
    };
    std::vector<ChoiceRow> legendaryChoices_;
    // An option one random line holds cannot roll on another (owner, 2026-11-11: Pantheon's Elegy's Dirges), unless the
    // legendary has random_repeats (False God's Skin: owner, 2026-12-09; Chaotic Ending: owner, 2027-01-02).
    void refreshChoiceDuplicates();
    bool choiceRepeats_ = false;   // the open legendary's random lines may repeat an option (legendaries.json random_repeats)
    void addLegendaryChoice(const nlohmann::json& legendary, const std::string& group, const nlohmann::json& saved);
    // One fixed line's row: its roll, Corroded and, for a line with lower tiers, its tier; saved: {corroded, tier, values}.
    void addLegendaryLine(const nlohmann::json& line, const nlohmann::json& saved);
    // The crafting board (crafted gear and Vorax limbs).
    AffixRow& rowAt(int slot);
    const AffixRow& rowAt(int slot) const;
    void refreshBoard();
    void settlePicks();
    void refreshHeader();
    void refreshPicker();
    // The picker (tabs, rolls, rows) is one widget, on the crafted board or on a legendary belt's (CraftBlend.cpp).
    void placePicker();
    void addLegendaryBlend(QVBoxLayout* column);
    QLineEdit* makeBlendSearch();
    void showBlend(BoardSlot* tile, QLabel* head);
    static QPixmap blendPicture(const QString& ritual);
    static QPixmap sequenceRing(bool advanced, int across);   // across: the width the picture is shown at
    void refreshLegendaryBlend();
    void fitLegendaryPage();   // a list to pick from takes the window's height
    QWidget* pickBox_ = nullptr;
    QHBoxLayout* affixBoard_ = nullptr;
    QHBoxLayout* legendaryBoard_ = nullptr;
    QVBoxLayout* legendaryColumn_ = nullptr;
    QWidget* legendaryDetailBox_ = nullptr;   // the chosen line's editor
    QVBoxLayout* legendaryDetail_ = nullptr;
    QLabel* legendaryBlendHead_ = nullptr;
    BoardSlot* legendaryBlend_ = nullptr;
    bool blendOpen_ = false;   // a legendary's Blending slot is the chosen one
    QLineEdit* blendSearch_ = nullptr;
    std::vector<std::string> boardTiers(int slot) const;
    BoardSlot* slotButtons_[10] = {};   // 0-5 the affixes, 6 the TOWER Sequence, 7 the Blending, 8-9 the base affixes
    QVBoxLayout* baseRollPage_[2] = {};   // the base affixes' rolls, on detail pages 8 and 9
    void placeBaseRolls();
    int baseAffixTier(const QString& text, bool* corroded = nullptr) const;   // tlidb's tier; a Corrosion Base is corroded
    int maxBaseAffixes() const;
    QLabel* baseHead_ = nullptr;
    QWidget* detailBox_ = nullptr;
    std::function<ItemCard(const nlohmann::json&)> cardMaker_;
    QHBoxLayout* buttonRow_ = nullptr;   // Undo, Redo, OK, Cancel
    ItemCardPopup* previewPopup_ = nullptr;
    QLabel* sideHead_[2] = {};
    QLabel* sequenceHead_ = nullptr;
    QLabel* blendHead_ = nullptr;
    QTabBar* libraryTabs_ = nullptr;
    QLabel* boardHint_ = nullptr;
    TierBar* tierBar_ = nullptr;
    QScrollArea* pickArea_ = nullptr;
    QVBoxLayout* pickLayout_ = nullptr;
    QLabel* boardWarning_ = nullptr;
    QPushButton* emptySlot_ = nullptr;
    QStackedWidget* slotDetail_ = nullptr;
    QLabel* itemPicture_ = nullptr;
    QLabel* itemName_ = nullptr;
    QLabel* itemInfo_ = nullptr;
    QPushButton* changeBase_ = nullptr;
    QLabel* baseNote_ = nullptr;
    void addNameRows(QVBoxLayout* column);
    void refreshChangeBase();
    void pickBase();
    void showLost(const QStringList& lost);
    int boardSlot_ = 0;
    int boardMode_ = -1;    // the picker's tabs: 0 affixes (4 with Organ Grafts), 1 Sequences, 2 blends, 3 base affixes
    // Organ grafts on the board.
    QString slotShown(int slot) const;   // slotText in the app's language
    int graftAt(int slot) const;   // the graft (0, 1) on affix slot 0-5, or -1
    void graftLine(int slot, const QString& legendary, const QString& line);
    void refreshOrganGrid();
    void reflowGrafts();
    QWidget* organChooser_ = nullptr;
    QLineEdit* organSearch_ = nullptr;
    QTabBar* organTabs_ = nullptr;   // a gear slot each; the tab data is its English name
    QString organTabFor_;            // the legendary whose tab was opened last
    TileGrid* organGrid_ = nullptr;
    QLabel* organNote_ = nullptr;
    QString organChoice_;     // the legendary shown in the Organ Grafts tab before a line is grafted
    QString organGridKey_;    // what the grid shows now (rebuilt only when it changes)
    int pendingTab_ = -1;   // the tab a newly selected slot opens on
    bool tabsUpdating_ = false;
    std::string tierChoice_;   // "Tier:" ("1")
    // The legendary board: one button per line, each showing that line's editor alone.
    void buildLegendaryBoard();
    void refreshLegendaryBoard();
    QVBoxLayout* legendarySlotsLayout_ = nullptr;
    QFormLayout* headForm_ = nullptr;   // Item, Gear type, Base, Item level, Corrosion, Energy
    // The item's Energy (gearenergy), set while it is crafted: at its most it stays so when another base holds more or less.
    ValueSlider* energy_ = nullptr;   // null when only read for its card
    int energyMost_ = 0;              // for the base as it is
    void addHeadRows();
    void refreshEnergy(bool first = false);
    void setEnergy(int energy);
    QLabel* legendaryDetailHint_ = nullptr;
    std::vector<BoardSlot*> legendaryButtons_;
    std::vector<QWidget*> legendaryHolders_;
    int legendarySel_ = -1;
    // The legendary's lines in the game's order: each fixed line (its index) and random line (its ChoiceRow).
    void forEachLegendaryLine(const std::function<void(std::size_t)>& fixed,
                              const std::function<void(const ChoiceRow&)>& random) const;
    RollEditor* blendingRoll_;
    RollEditor* towerRoll_;
    // The DPS strip (setDpsPreview).
    DpsPreview dpsPreview_;
    DpsStrip* dpsStrip_ = nullptr;
    // A mod's place among the item's lines (lineSections); at -1: not there yet.
    struct ModPlace {
        std::string section;
        int at = -1;
        bool operator==(const ModPlace&) const = default;
    };
    // One pick of a list: the mod it puts there (empty text: none) and the place it takes.
    struct ModPick {
        PickRow* row = nullptr;
        ModPlace there;        // what it replaces
        std::string section;   // the new mod's
        QString text;          // its lines, rolls at their top unless `values`
        std::vector<double> values;
        bool same = false;     // the mod already there: picking it changes nothing
        QString organ;         // a graft's legendary and normal text (text: corroded when the limb's corrosion has it)
        QString organText;
    };
    struct ItemNow;            // the item as it stands, its lines by place
    ModDps* modDps_ = nullptr;
    std::vector<ModPick> picks_;   // the picker's rows that can be picked
    void refreshModDps();
    ModDpsPass modDpsPass();
    void slotAsks(const std::shared_ptr<const ItemNow>& now, ModDpsPass& pass);
    void pickAsks(const std::shared_ptr<const ItemNow>& now, ModDpsPass& pass);
    void legendaryAsks(const std::shared_ptr<const ItemNow>& now, ModDpsPass& pass);
    void boxAsks(const std::shared_ptr<const ItemNow>& now, ModDpsPass& pass, QComboBox* box, RollEditor* roll, const ModPlace& there);
    ModPlace placeOf(int slot) const;
    nlohmann::json itemWith(const ItemNow& now, const ModPick& pick) const;
    ModDpsAsk askFor(const std::shared_ptr<const ItemNow>& now, const QString& id, const ModPick& pick, bool own) const;
    ModPick affixPick(int slot, long long family, const std::string& tier) const;
    ModPick graftPick(int slot, const QString& legendary, const nlohmann::json& line) const;
    QString choiceText(const ChoiceRow& c, int option) const;
    CraftUndo* undo_ = nullptr;
    void addButtons(QVBoxLayout* outer);   // Undo, Redo, OK, Cancel
    void readItem();
    void openFirstSlot();
};
