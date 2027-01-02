#pragma once

#include <map>

#include "CraftDialog.h"
#include "GearView.h"

#include <QStringList>
#include <QThreadPool>
#include <QWidget>

#include "SkillCard.h"
#include "SkillPicker.h"

#include <memory>

#include <nlohmann/json.hpp>

#include <atomic>
#include <functional>
#include <optional>
#include <set>
#include <utility>
#include <vector>

// A Divinity Canvas support's (Noble, Magnificent) lines for a tier: the card's fixed lines, then the tier's rolled
// ones (skills.json "tiers", scraper `canvas`). Without tiers, the card text's lines.
std::vector<std::string> canvasLines(const nlohmann::json& card, const std::string& tier);
// The tier a canvas support entry uses: its "tier"; else the tier whose lines the card text shows (entries made
// before tiers, whose rolls were read against that text); else the best (the last).
std::string canvasTier(const nlohmann::json& card, const nlohmann::json& sup);
// A slotted support's roll for its hover card: a Noble or Magnificent one's stars and lines, an Activation Medium's
// rolled lines (empty for any other support).
SkillCard::Roll supportRollOf(const nlohmann::json& skillData, const nlohmann::json& sup);

struct DpsAsk;
class QButtonGroup;
class QGridLayout;
class QFormLayout;
class HexButton;
class SkillBoard;
class QCheckBox;
class QTimer;
class QGroupBox;
class QSpinBox;
class ValueSlider;
class QLabel;
class QComboBox;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;

// The editors change the build JSON in place and emit changed(); the window recalculates from it,
// so saving writes back exactly what is shown.

// Skills as the game slots them: 5 active skill slots (slot 1 is the main skill), passive skills, and 5
// support slots per skill. Slot-bound supports only appear in their slot: Activation Mediums in 1, the
// skill's Magnificent canvas supports in 3, its Noble ones in 5. Mediums pick tier, bonus and rolls;
// canvas supports pick stars and rolls. Every skill and leveled support has a gem level (1-20, 20 when
// unset), for leveling builds; "+X Skill Level" mods add on top in the engine.
class SkillsEditor : public QWidget {
    Q_OBJECT

public:
    SkillsEditor(const nlohmann::json& skillData, const nlohmann::json& traitData, QWidget* parent = nullptr);
    static bool isCanvasSupport(const std::string& name);   // a Noble or Magnificent one
    // A canvas support's or an Activation Medium's lines at the entry's tier, with their ranges; empty for another.
    static QStringList supportTemplate(const nlohmann::json& card, const nlohmann::json& entry);
    // keepView (Undo/Redo): the selection stays where it is when it still exists.
    void setBuild(nlohmann::json* build, bool keepView = false);
    const nlohmann::json& skillData() const { return skillData_; }
    // Synthetic Troop Module affixes (module_affixes.json), offered for a selected Module skill.
    void setModuleAffixes(const nlohmann::json& affixes);
    // The types of the weapons a build holds (tob::heldTypes), to grey out the skills they cannot use; unset: none is.
    // Whether the build as last worked out has Knowledgeable: Focus Skills then go in the Active slots too.
    void setFocusInActive(std::function<bool()> allowed) { focusInActive_ = std::move(allowed); }
    void setHeldTypes(std::function<std::vector<std::string>(const nlohmann::json&)> held) { heldTypes_ = std::move(held); }
    // Why a skill, or a support of it, is greyed out, for its card and the Summary tab; empty when it works.
    QString skillGreyReason(const std::string& kind, int index) const;
    QString supportGreyReason(const std::string& kind, int index, int support) const;
    // What the Upgrades tab may put in place of the support in slot `slot` of skill `index`: ready entries at that support's
    // level, those the skill can take with its other supports. None for an empty slot, one a trait or item holds, or an
    // Activation Medium's (it sets how the skill is cast), and no Medium is offered.
    std::vector<nlohmann::json> supportOptions(const std::string& kind, int index, int slot);
    // Supports a hero trait puts in a fixed slot, e.g. "Tanglable Main Active Spell Skills are supported
    // by Clockwork Core, replacing the support skill in the second support skill slot". Returns true if
    // the build changed.
    static bool applyTraitSupports(nlohmann::json& build, const nlohmann::json& skillData, const nlohmann::json& traitData);
    // A skill a picked trait node puts in an Active slot in place of whatever was there (tlidb hovers): Youga's
    // Spacetime Dictator, Conqueror and Overlord. `effect` is the node's line, `text` what its hover says.
    struct TraitSkill {
        const char* tree;
        const char* node;
        const char* effect;
        int slot;   // 0-based Active slot
        const char* skill;
        const char* text;
    };
    static const std::vector<TraitSkill>& traitSkills();
    // A worn item's "Replaces the Main Skill with Lv. N <skill>" (Immolating World) puts that skill in slot 1 at that
    // level, keeping the slot's supports, and takes it out again when the item comes off. True when the build changed.
    static bool applyGrantedMain(nlohmann::json& build, const nlohmann::json& skillData);
    // Moves a build's skills and supports into the slots (used on load; keeps every entry).
    static void normalize(nlohmann::json& build, const nlohmann::json& skillData);
    // Energy from the last calculation (character level + gear), for the board's count and locked slots.
    void setEnergy(double total, double spent);
    // Each skill's level with its "+X Skill Level" modifiers (BuildState::skillLevels), shown after its gem level.
    // `slotNames`: BuildState::slotNames.
    void setSkillLevels(const std::map<std::string, int>& levels, const std::vector<std::string>& slotNames = {});
    // Drag and drop (also used by the self-test). Skills swap within their own list ("active" or "passive");
    // supports swap within the selected skill. A move that breaks a slot rule changes nothing and returns false:
    // Activation Mediums, Magnificent and Noble supports stay in their own slot, and a slot a hero trait
    // filled can be neither moved nor replaced.
    bool moveSkill(const std::string& kind, int from, int to);
    bool canMoveSupport(int from, int to);
    bool moveSupport(int from, int to);
    // Empties a slot; the later supports move up into it, those with a required slot staying put.
    bool canRemoveSupport(int slot);
    bool removeSupport(int slot);
    // Main-skill DPS of a build; when set, hovering a support in a slot's dropdown shows the DPS change of
    // putting it there (or that its card rules this skill out).
    void setDpsFunction(std::function<double(const nlohmann::json&)> dps) { dpsOf_ = std::move(dps); }
    // That tooltip for support `name` ("(Empty)" to clear) in support slot `slot` of the selected skill.
    QString supportTooltip(int slot, const QString& name);
    void selectSkillForTest(const std::string& kind, int index) { selectSkill(kind, index); }
    std::pair<std::string, int> selectedSkillForTest() const { return {selKind_, selIndex_}; }
    void selectSupportForTest(int slot) {
        selSupport_ = slot;
        selAmmo_ = -1;
        showSupportDetails();
    }
    // The skill and level a hexagon's hover card shows ("active:0", "passive:1", "centre", "support:2").
    std::pair<QString, int> cardForTest(const QString& where);
    // The Summary tab's hover (read-only): `kind` ("active" or "passive") skill `slot`'s card, or with support >= 0
    // one of its supports', as its hexagon shows it, beside `anchor` (global).
    void showSummaryCard(const std::string& kind, int slot, int support, const QRect& anchor, QScreen* screen);
    // The card of any skill or support as a build keeps it (the version history), at the level it has of its own.
    void showEntryCard(const nlohmann::json& entry, bool support, const QRect& anchor, QScreen* screen, const CardBanner& banner = {}) const;
    bool supportGreyForTest(int slot) const;
    bool skillGreyForTest(const std::string& kind, int index) const;
    SkillCard::Roll supportRollForTest(int slot) {
        const nlohmann::json* sup = hexEntry(QString("support:%1").arg(slot));
        return sup ? supportRoll(*sup) : SkillCard::Roll{};
    }
    // The pickers that replace the dropdowns (owner, 2026-11-02), also for the self-test: a skill slot's picker, and
    // the selected skill's support picker opened from support slot `slot` (supports that fit it and are not on it yet,
    // best DPS first; picks go in that slot when it holds a support). setSkillAt and applySupports put their picks in.
    std::unique_ptr<SkillPicker> skillPicker(const std::string& kind, int index);
    std::unique_ptr<SkillPicker> supportPicker(int slot);
    // "" empties the slot; `level` > 0 is the skill's base gem level (the picker's), set in the same Undo step.
    bool setSkillAt(const std::string& kind, int index, const QString& name, int level = 0);
    // Ranger of Glory's Special Ammo (owner, 2026-11-08): a section under the passive skills while the traits open its
    // slots, mirroring the Hero tab's (HeroEditor's rules): each slot's support, its gem level and the level with
    // "+X Skill Level" modifiers. The rows shown ("1: Test Power Lv 20 (23)"), and putting a support in a slot.
    QStringList ammoRowsForTest() const;
    bool setSpecialAmmo(int slot, const QString& support);
    // A single click on a slot selects it (a Magnificent or Noble support opens the stars and roll pane below the
    // board); a double click opens its picker. The pane's title when shown, and its stars box.
    void clickAmmoForTest(int slot);
    QString canvasPaneForTest() const;
    void setCanvasStarsForTest(int stars);
    bool skillLocked(const std::string& kind, int index) const;   // given by an item or a trait: not replaced here
    int applySupports(const std::vector<SkillPicker::Placement>& places, int level = 0);   // level > 0: their base gem level
    // The skill picker's: each skill's DPS in slot `index` as picking it puts it there (the main skill's slot), or the
    // change it makes (the others).
    SkillPicker::RankJob skillRankJob(const std::string& kind, int index, const QStringList& names, int level = 20);
    SkillPicker::RankJob supportRankJob(int slot, const std::vector<SkillPicker::Placement>& pending, const QStringList& names,
                                        int level = 20);
    QComboBox* rankSupportsForTest(int slot) {
        rankSupports(slot);
        return supportSlots_[slot];
    }

signals:
    void changed();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    std::function<double(const nlohmann::json&)> dpsOf_;
    std::function<std::vector<std::string>(const nlohmann::json&)> heldTypes_;
    std::function<bool()> focusInActive_;
    bool focusOffered_ = false;   // what the Active slots' lists were last filled with
    void showGreySkills();
    void showHandCast(int i);
    void selectSkill(const std::string& kind, int index);
    nlohmann::json* selectedSkill();
    nlohmann::json* selectedSupport();
    void refresh();
    void showSupports();
    void placeBoard();
    void showSupportDetails();
    QStringList supportsForSlot(int k, const QString& skill, const std::vector<std::string>& alongside) const;
    // What support slot k's dropdown offers: "(Empty)" where the slot can be emptied, then the supports that can go in it.
    QStringList supportOptions(int k);
    void initSupport(nlohmann::json& sup);
    void storeCanvasLines(nlohmann::json& sup);
    void showMedium();
    void mediumEdited();
    void makeMagiBox();   // the Spirit Magi in the map, with who Iris is Merged with
    void showModuleAffixes();
    void rankSupports(int slot);
    void openSkillPicker(const std::string& kind, int index);
    void putActive(int i, const QString& name);    // active slot i's dropdown handler
    void putSkill(const std::string& kind, int i, const QString& name);
    // Puts `name` in `build`'s slot as a pick does: a new skill with the slot's supports (greyed out where they do not fit) and
    // its Enabled and Full DPS ticks, the same one at another level (0: as is).
    static void placeSkill(nlohmann::json& build, const std::string& kind, int index, const std::string& name, int level,
                           const nlohmann::json& skillData, const nlohmann::json& traitData);
    void putPassive(int i, const QString& name);
    void setPickedLevel(nlohmann::json& sup, int level) const;   // a picked support's base gem level   // passive slot i's dropdown handler
    void openSupportPicker(int slot);
    void refreshAmmo();
    static QString handCastTip();
    bool triggerOnly(const nlohmann::json& slot) const;   // only its item's trigger casts it (Barrier Burst)
    void addSlotChecks(int i, QGridLayout* activeGrid);   // slot i's Full DPS and Hand Cast boxes
    void showRotationBoxes();   // the rotation boxes only where a rotation counts
    void selectAmmo(int slot);   // -1: none (a skill or support slot is selected)
    void openAmmoPicker(int slot);
    nlohmann::json* ammoEntry(int slot);   // the slot's support entry in the build (made an object), or null
    // Hover cards: a hexagon (`where` as cardOnHex takes it) or a dropdown's lists.
    void watchCardHover(QWidget* hex, const QString& where);
    void watchCardHover(QComboBox* combo);
    std::pair<QString, int> cardOnHex(const QString& where);
    const nlohmann::json* hexEntry(const QString& where);
    // A slotted Noble/Magnificent support's or Activation Medium's roll for its card (stars 0 and nothing rolled for
    // other supports).
    SkillCard::Roll supportRoll(const nlohmann::json& sup) const;

    bool traitLocked(int supportSlot) const;   // the selected skill's support slot holds what something else placed
    QSpinBox* levelBox(std::function<nlohmann::json*()> entry);
    // `key` names the skill in setSkillLevels' map ("<skill>|<support>" for a support).
    void showLevel(QSpinBox* box, const nlohmann::json* entry, bool leveled, const std::string& key);
    void showModifiedLevel(QSpinBox* box);
    // The name the calculation reads slot `index`'s skill under: its key in skillLevels_ ("Thunder Spike (2)" for a second copy).
    std::string slotKey(const std::string& kind, int index) const;
    std::map<std::string, int> skillLevels_;
    std::vector<std::string> slotNames_;
    std::map<QSpinBox*, std::string> levelKeys_;
    std::map<QSpinBox*, QLabel*> levelLabels_;   // "(24)" after the box
    QWidget* withModifiedLevel(QSpinBox* box);

    const nlohmann::json& skillData_;
    const nlohmann::json& traitData_;
    nlohmann::json* build_ = nullptr;
    QStringList activeNames_;
    QStringList passiveNames_;
    QStringList magusNames_;   // the "Summon ... Magus" skills: Iris's base traits let them in the Active slots too
    QStringList focusNames_;   // Focus Skills: Knowledgeable lets them in the Active slots too
    bool magiInActiveSlots() const;
    bool focusInActiveSlots() const { return focusInActive_ && focusInActive_(); }
    QStringList passivesForActive() const;   // the Passive skills the Active slots take now
    void collectSkillNames();
    QStringList supportNames_;
    std::string selKind_ = "active";
    int selIndex_ = 0;
    int pickLevel_ = 0;   // the base gem level a skill put in by a picker takes (0: the default)
    int selSupport_ = 0;
    QButtonGroup* skillGroup_;
    // The slot dropdowns stay as the slots' state (hidden; the pickers set them) until a later pass replaces them.
    QComboBox* activeSlots_[5];
    QPushButton* activePick_[5];    // the skill's name: a click opens the picker
    QPushButton* passivePick_[4];
    QComboBox* passiveSlots_[4];
    QCheckBox* passiveEnabled_[4];
    QSpinBox* activeLevel_[5];
    QCheckBox* activeFullDps_[5];   // "Include in full DPS"; the main skill (slot 1) always is
    QSpinBox* activeRotation_[5];   // casts per rotation: "rotation_casts" (0 / "-": not in a rotation)
    QCheckBox* activeHandCast_[5];  // "Hand Cast": off writes "hand_cast": false (only Media, Preparation or triggers cast it)
    QSpinBox* passiveLevel_[4];
    QCheckBox* passiveFullDps_[4];   // a Spirit Magus' damage in the full DPS; other passive skills deal none
    QSpinBox* supportLevel_[5];
    QGroupBox* ammoBox_ = nullptr;
    int selAmmo_ = -1;   // the selected Special Ammo slot: the pane below the board edits its support
    QWidget* ammoRow_[3] = {};
    HexButton* ammoHex_[3] = {};
    QPushButton* ammoPick_[3] = {};
    QSpinBox* ammoLevel_[3] = {};
    QLabel* ammoNote_[3] = {};
    HexButton* activeHex_[5];
    HexButton* passiveHex_[4];
    SkillBoard* board_;
    QLabel* lostSupports_;   // under the board after a pick: a support a trait's own took the place of
    HexButton* centreHex_;
    QWidget* supportCell_[5];
    HexButton* supportHex_[5];
    double energyTotal_ = -1, energySpent_ = 0;
    std::string supportsKey() const;
    std::string supportsShown_;   // supportsKey() when showSupports last ran
    QButtonGroup* supportGroup_;
    QComboBox* supportSlots_[5];
    QGroupBox* mediumBox_;
    QFormLayout* mediumTierForm_;
    std::vector<QComboBox*> mediumTierBoxes_;   // one per line group (tob::mediumGroups)
    QComboBox* mediumBonus_;
    RollEditor* mediumRoll_;
    QGroupBox* canvasBox_ = nullptr;
    QSpinBox* canvasStars_;
    QComboBox* canvasTier_;
    QLabel* canvasTierLabel_;
    RollEditor* canvasRoll_;
    // The support dropdowns ranked by DPS: per slot, the build it was worked out for and each option's DPS change.
    std::map<int, std::pair<std::size_t, std::vector<std::pair<QString, double>>>> supportRanks_;
    std::map<int, double> supportRankBase_;   // the build's DPS those changes are from
    // The ranks' key for the build and selected skill now.
    std::size_t rankKey() const;
    // A hover card for the hexagon or list row under `pos` in `widget`; false when there is nothing there.
    void showCardAt(QWidget* widget, const QPoint& pos);
    nlohmann::json moduleAffixes_ = nlohmann::json::object();   // module_affixes.json
    QGroupBox* moduleBox_;
    QGroupBox* magiBox_;          // Spirit Magi in the map: how many of each summon skill's Magi are out (2 across them all)
    QFormLayout* magiForm_;
    QStringList magiShown_;       // the skills magiForm_ has rows for (rebuilt only when they change, never under a spin box's own signal)
    QWidget* mergedRow_;          // Iris's Vigilant Breeze: the Spirit Magus you are Merged with
    QComboBox* mergedMagus_;
    QFormLayout* moduleForm_;
    QComboBox* moduleVariant_;   // Normal (2 affixes), Ultimate (3), Single-affix (1)
    std::vector<QComboBox*> moduleBoxes_;
    std::string moduleLayout_;
    bool updating_ = false;
};

// Gear, laid out as the game's: the worn slots in two columns (Helmet and Chest, Necklace and Gloves, Belt and Boots,
// the rings L and R, the weapons M and S) and the inventory beside them as a grid of item cards. Hovering a card
// shows the item as the game's tooltip shows it, with the DPS change of wearing or removing it. Double-click or drag
// an item onto a slot to wear it; right-click for the other actions. The build keeps "inventory" (items with an "id")
// and "equipped" (slot -> id); the worn items are also written to "items", which is what the engine reads.
QPixmap itemPicture(const nlohmann::json& item);   // of its legendary, base or Vorax limb

class GearEditor : public QWidget {
    Q_OBJECT

public:
    GearEditor(const CraftData& data, QWidget* parent = nullptr);
    ~GearEditor() override;
    const CraftData& craftData() const { return data_; }
    // keepView (Undo/Redo): the selection stays where it is when it still exists.
    void setBuild(nlohmann::json* build, bool keepView = false);
    // Main-skill DPS of a build; when set, hovering an item shows the DPS change of wearing or removing it.
    void setDpsFunction(std::function<double(const nlohmann::json&)> dps) { dpsOf_ = std::move(dps); }
    // The DPS rows of inventory item `id`'s card (also used by the self-test).
    QString dpsTooltip(long long id) const;
    // The DPS change of wearing item `id` (0 = nothing) in `slot`.
    QString slotTooltip(const QString& slot, long long id) const;
    // The Crafter's DPS strip for `item` (inventory item `id` being edited, or a new one with a fresh id): worn in its
    // slot, or else in the first open slot it fits (an empty one first), against the build as it is
    // (also used by the self-test).
    void previewDps(CraftDialog& dialog, long long id, const nlohmann::json& item);
    QStringList slotChoices(const QString& slot) const;   // what a slot's menu offers, "(Empty)" first (self-test)
    QStringList inventoryLabels() const;                  // every inventory item, with where it is worn (self-test)
    ItemCard shownCard(long long id) const;               // and in the running language
    ItemCard cardFor(long long id) const;                 // item `id`'s card as the game shows it (self-test)
    // A new item's Energy at its most (a tester's request, 2026-12-23); rings, necklaces and belts have none.
    nlohmann::json withFullEnergy(nlohmann::json item) const;
    ItemCard cardForItem(const nlohmann::json& item) const;   // any item's card (the New item wizard's bases)
    // The Summary tab (read-only): the worn slots in this tab's order, a slot's tile filled as this tab's (empty when
    // nothing is worn there), the item worn in a slot (0: none), what taking it off would change, and the Details view.
    static QStringList wornSlots();
    void fillWornTile(ItemTile* tile, const QString& slot) const;
    void fillItemTile(ItemTile* tile, const nlohmann::json& item) const;   // the same for any item (the version history)
    long long wornId(const QString& slot) const;
    DpsAsk takeOffAsk(const QString& slot) const;
    bool detailsView() const;
    void searchInventory(const QString& text);   // as typing in the inventory's search box
    int inventoryShown() const;                    // tiles the inventory grid shows
    // Wears item `id` in `slot` (0 empties it); an item worn elsewhere moves. False when it does not fit.
    bool wear(const QString& slot, long long id);
    void select(long long id);
    // Adds items read from the game log (gamelog::importGear: slot + craft block) to the inventory and wears each in
    // its slot, with `energy[i]` (when given) as item i's Energy. Returns how many were added.
    int importItems(const std::vector<std::pair<std::string, nlohmann::json>>& items, const std::vector<int>& energy = {});
    long long ownCopy(const nlohmann::json& item, long long worn, const std::set<long long>& taken);
    // An inventory item (no id yet) made by the Crafter from an imported "craft" block, for crafter slot `slot`.
    nlohmann::json itemFromCraft(const std::string& slot, const nlohmann::json& craft, int energy);
    // Adds items (from itemFromCraft) to the inventory, worn nowhere: one change, so one Undo step. How many were added.
    int addToInventory(const std::vector<nlohmann::json>& items);
    // A tile showing `item` (any item, in the inventory or not) as the inventory grid does.
    void fillTile(ItemTile* tile, long long id, const nlohmann::json& item) const;
    // Batch delete (owner, 2026-11-22): the inventory items ticked in the picker, after one question (`ask`); worn
    // items are never in the grid, so never deleted. One change, so one Undo brings them all back. How many went.
    int deletePicked(bool ask = true);
    InventoryPicker* pickerForTest() const { return picker_; }
    void clickTileForTest(long long id, Qt::KeyboardModifiers mods);   // as clicking its inventory tile

signals:
    void changed();
    void importFromGame();   // "Import from game...": the main window shows the price-checked items

protected:
    void showEvent(QShowEvent* e) override;

private:
    // An item's DPS rows before they are worked out: each row's text, with kChange where its change goes, and the build
    // that gives it.
    struct DpsNote {
        static constexpr QChar kChange{0xE000};
        QString title;
        std::vector<std::pair<QString, nlohmann::json>> rows;
        QString text(const QStringList& changes) const;
    };
    DpsNote dpsNote(long long id) const;
    QString hoverDps(long long id);
    void startDps(long long id, const DpsNote& note);
    void readAhead();
    // A copy of the build with `id` worn in `slot` (0 = slot emptied), its worn items rewritten for the engine.
    nlohmann::json withWorn(const QString& slot, long long id) const;
    const nlohmann::json* findItem(long long id) const;
    // "Headless Cleric Wand #2 (+30% Cast Speed)" when another inventory item has the same name: a number, and
    // the first line no same-named item shares.
    QString itemLabel(const nlohmann::json& item) const;
    // The same in the app's language (Lang.h), for what the tab shows.
    QString shownLabel(const nlohmann::json& item) const;
    QString shownName(const nlohmann::json& item) const;
    QString labelOf(const nlohmann::json& item, bool shown) const;
    nlohmann::json& inventory();
    nlohmann::json* selectedItem();
    nlohmann::json* itemById(long long id);
    long long nextId();
    void migrate();
    void moveCustomItems();
    void syncEquipped();
    void refresh();
    void showItem();
    void newItem();
    void editItem();
    void duplicateItem();
    void deleteItem();
    void clickTile(long long id, Qt::KeyboardModifiers mods);
    bool fits(const QString& slot, const nlohmann::json& item) const;
    bool isTwoHanded(const nlohmann::json& item) const;
    bool slotOpen(const QString& slot) const;   // false for the off hand under a two-handed weapon
    QString wornSlot(long long id) const;
    // Only 1 Vorax Gear can be worn (tlidb's limb pages): the slot of a worn Vorax item other than `id`, if `id` is one
    // (empty otherwise), and taking it off.
    QString otherVoraxSlot(const nlohmann::json& equipped, long long id) const;
    void takeOffOtherVorax(nlohmann::json& equipped, long long id) const;
    QString rarityOf(const nlohmann::json& item) const;
    QPixmap pictureOf(const nlohmann::json& item) const { return itemPicture(item); }
    void hoverTile(ItemTile* tile);
    void slotMenu(const QString& slot, const QPoint& at);
    void itemMenu(long long id, const QPoint& at);
    void wearBest(long long id);

    nlohmann::json* build_ = nullptr;
    const CraftData& data_;
    std::vector<std::pair<QString, ItemTile*>> slots_;   // slot name -> its tile
    TileGrid* bag_;
    QLineEdit* bagSearch_;   // filters the inventory grid by name or line
    QLabel* bagTitle_;
    InventoryPicker* picker_;   // batch selection in the inventory grid
    QCheckBox* details_;   // the cards' Details view (tiers, section counts, roll ranges)
    long long selectedId_ = 0;
    QLabel* selectedTitle_;
    QLineEdit* name_;
    ValueSlider* energy_;
    QPlainTextEdit* lines_;
    QWidget* linesBox_;
    QPushButton* editButton_;
    QPushButton* duplicateButton_;
    QPushButton* deleteButton_;
    QPushButton* wearButton_;
    QLabel* warning_;
    ItemCardPopup* popup_;
    bool updating_ = false;
    std::function<double(const nlohmann::json&)> dpsOf_;
    // Cards of crafted items by their saved form: reading one goes through the crafter, so it is done once.
    mutable std::map<std::string, ItemCard> cards_;
    QTimer* readTimer_;   // readAhead
    // The hovers' DPS: worked out for *dpsBuild_, known by item id; dpsRun_ counts the builds.
    QThreadPool dpsPool_;
    std::shared_ptr<const nlohmann::json> dpsBuild_;
    std::optional<double> dpsBase_;
    std::map<long long, QString> dpsKnown_;
    std::set<std::pair<int, long long>> dpsRunning_;
    std::shared_ptr<std::atomic<long long>> dpsWanted_ = std::make_shared<std::atomic<long long>>(0);   // the item hovered last
    int dpsRun_ = 0;
    // While previewDps builds a copy, findItem sees this item (the one in the Crafter) as inventory item craftedId_.
    mutable const nlohmann::json* crafted_ = nullptr;
    mutable long long craftedId_ = 0;
};
