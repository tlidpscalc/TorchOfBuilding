#include "NewItemWizard.h"

#include "GameImages.h"
#include "Lang.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }
std::string ss(const QString& s) { return s.toStdString(); }

// The kinds' and slots' names, looked up where one is shown (the code goes by the English).
[[maybe_unused]] constexpr const char* kWords[] = {
    QT_TRANSLATE_NOOP("NewItemWizard", "Crafted Item"), QT_TRANSLATE_NOOP("NewItemWizard", "Vorax Crafting"),
    QT_TRANSLATE_NOOP("NewItemWizard", "Legendary"),
    QT_TRANSLATE_NOOP("NewItemWizard", "Helmet"), QT_TRANSLATE_NOOP("NewItemWizard", "Chest"),
    QT_TRANSLATE_NOOP("NewItemWizard", "Gloves"), QT_TRANSLATE_NOOP("NewItemWizard", "Boots"),
    QT_TRANSLATE_NOOP("NewItemWizard", "Belt"),   QT_TRANSLATE_NOOP("NewItemWizard", "Necklace"),
    QT_TRANSLATE_NOOP("NewItemWizard", "Ring"),   QT_TRANSLATE_NOOP("NewItemWizard", "Spirit Ring"),
    QT_TRANSLATE_NOOP("NewItemWizard", "Shield"), QT_TRANSLATE_NOOP("NewItemWizard", "Weapon")};

QString shown(const QString& english) { return NewItemWizard::tr(english.toUtf8().constData()); }

// Small enough that the game's pictures (112 x 160) stay sharp on a scaled screen (owner, 2027-01-02: bigger ones were too big).
// Ten weapon types, bases or legendaries to a row of the window as it opens.
constexpr QSize kWindow(1080, 720), kKindTile(132, 172), kSlotTile(112, 150), kTypeTile(98, 146), kBaseTile(98, 130), kLegendaryTile(98, 98);

ItemTile* pictureTile(const QString& colour, const QString& picture, const QString& label, QSize size, double letters, int lines = 1) {
    auto* tile = new ItemTile;
    tile->setDraggable(false);   // nothing to drop it on here
    tile->setFixedSize(size);
    QFont f = tile->font();
    f.setPointSizeF(f.pointSizeF() * letters);
    tile->setFont(f);
    tile->setItem(1, colour, gearImage(ss(picture)), label);
    tile->setCaption(label, lines);
    tile->setAccessibleName(label);
    return tile;
}

const nlohmann::json& list(const nlohmann::json& of, const char* key) {
    static const nlohmann::json none = nlohmann::json::array();
    const auto it = of.find(key);
    return it != of.end() && it->is_array() ? *it : none;
}

bool twoHanded(const nlohmann::json& type) {
    for (const auto& b : list(type, "bases"))
        if (qs(b.value("category", "")).contains("two", Qt::CaseInsensitive)) return true;
    return false;
}

QString statOf(const QString& type) {
    const QString first = type.section(' ', 0, 0);
    return first == "STR" || first == "DEX" || first == "INT" ? first : QString();
}

QScrollArea* scrolled(QWidget* inner) {   // for a small window: a scroll bar only when it does not fit
    auto* scroll = new QScrollArea;
    scroll->setWidget(inner);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    return scroll;
}

} // namespace

NewItemWizard::NewItemWizard(const CraftData& data, CardFor cardFor, QWidget* parent)
    : QDialog(parent), data_(data), cardFor_(std::move(cardFor)) {
    setWindowTitle(tr("New item"));
    const QSize room = screen()->availableSize() * 0.92;
    resize(kWindow.boundedTo(room));
    // One-handed weapons go in either hand and shields only in the off hand, so the slots are Shield and Weapon, not hands.
    slots_ = {{"Helmet", "Helmet", "Long Night Sorcerer's Mask"},
              {"Chest", "Chest", "Long Night Sorcerer's Robe"},
              {"Gloves", "Gloves", "Long Night Sorcerer's Wristband"},
              {"Boots", "Boots", "Long Night Sorcerer's Boots"},
              {"Belt", "Belt", "Elder Sage Girdle"},
              {"Necklace", "Amulet", "Sacrificer's Necklace"},
              {"Ring", "Ring", "Imprisoned Darkness Ring"},
              {"Spirit Ring", "Ring", "Essence Spirit Ring"},
              {"Shield", "Off Hand", "Ninth Apostle's Magic Shield"},
              {"Weapon", "Main Hand", "Shadowless Swordsman's Blade"}};

    auto* outer = new QVBoxLayout(this);
    pages_ = new QStackedWidget;
    outer->addWidget(pages_, 1);
    popup_ = new ItemCardPopup(this);
    popup_->setDetails(true);
    popup_->hide();

    // In the order of Page.
    std::vector<std::pair<QString, ItemTile*>> kinds, slotTiles;
    const QString pictures[] = {"Shadowless Swordsman's Blade", "Vorax Limb: Head", "Pantheon's Elegy"};
    const QString colours[] = {"base", "vorax", "legendary"};
    for (int i = 0; i < 3; ++i) kinds.emplace_back(kindNames()[i], pictureTile(colours[i], pictures[i], shown(kindNames()[i]), kKindTile, 1.1));
    for (const Slot& s : slots_) slotTiles.emplace_back(s.label, pictureTile("base", s.picture, shown(s.label), kSlotTile, 1.0));
    pages_->addWidget(picturePage(kinds, 3));
    pages_->addWidget(picturePage(slotTiles, 5));
    for (const auto& [kind, tile] : kinds) connect(tile, &ItemTile::clicked, this, [this, kind] { chooseKind(kind); });
    for (const auto& [slot, tile] : slotTiles) connect(tile, &ItemTile::clicked, this, [this, slot] { chooseSlot(slot); });
    makeWeaponTypes();
    bases_ = new GearPicker(cardFor_, popup_);
    pages_->addWidget(bases_);
    limbPage_ = new QWidget;
    (new QVBoxLayout(limbPage_))->setContentsMargins(0, 0, 0, 0);
    pages_->addWidget(limbPage_);
    legendaries_ = new GearPicker(cardFor_, popup_);
    pages_->addWidget(legendaries_);
    connect(bases_, &GearPicker::picked, this, &NewItemWizard::take);
    connect(legendaries_, &GearPicker::picked, this, &NewItemWizard::take);

    auto* buttons = new QHBoxLayout;
    back_ = new QPushButton(tr("Back"));
    auto* cancel = new QPushButton(tr("Cancel"));
    for (QPushButton* b : {back_, cancel}) b->setAutoDefault(false);   // Enter in the search box presses neither
    buttons->addWidget(back_);
    buttons->addStretch();
    buttons->addWidget(cancel);
    outer->addLayout(buttons);
    connect(back_, &QPushButton::clicked, this, &NewItemWizard::goBack);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    open(Kinds);
}

// Big tiles in the middle of the page, `columns` to a row.
QWidget* NewItemWizard::picturePage(const std::vector<std::pair<QString, ItemTile*>>& tiles, int columns) {
    auto* inner = new QWidget;
    auto* grid = new QGridLayout(inner);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(14);
    const int rows = (static_cast<int>(tiles.size()) + columns - 1) / columns;
    for (int i = 0; i < static_cast<int>(tiles.size()); ++i) grid->addWidget(tiles[i].second, 1 + i / columns, 1 + i % columns);
    grid->setRowStretch(0, 1);
    grid->setRowStretch(rows + 1, 1);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(columns + 1, 1);
    return scrolled(inner);
}

// The weapon types, the one-handed ones first and the two-handed ones in rows of their own.
void NewItemWizard::makeWeaponTypes() {
    auto* inner = new QWidget;
    auto* column = new QVBoxLayout(inner);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(18);
    column->addStretch();
    for (const bool two : {false, true}) {
        auto* grid = new TileGrid;
        grid->setTileSize(kTypeTile);
        std::vector<ItemTile*> tiles;
        for (const QString& type : typesOf("Weapon")) {
            if (twoHanded(data_.gearTypes[ss(type)]) != two) continue;
            tiles.push_back(pictureTile("base", pictureOf(type), lang::name(type), kTypeTile, 1.0, 2));
            connect(tiles.back(), &ItemTile::clicked, this, [this, type] { chooseType(type); });
        }
        grid->setTiles(tiles);
        column->addWidget(grid);
    }
    column->addStretch();
    pages_->addWidget(scrolled(inner));
}

QString NewItemWizard::slotOf(const QString& type) const {
    const QString slot = craftSlotForType(type, data_.gearTypes[ss(type)]);
    for (const Slot& s : slots_)
        if (s.craftSlot == slot && (slot != "Ring" || s.label == type)) return s.label;
    return {};
}

// STR, DEX, INT as the game lists them; weapons by name, one-handed first.
QStringList NewItemWizard::typesOf(const QString& slot) const {
    QStringList out;
    for (auto it = data_.gearTypes.begin(); it != data_.gearTypes.end(); ++it)
        if (!it.key().starts_with("_") && slotOf(qs(it.key())) == slot) out << qs(it.key());
    const auto rank = [&](const QString& t) { return slot == "Weapon" ? int(twoHanded(data_.gearTypes[ss(t)])) : int(QStringList{"STR", "DEX", "INT"}.indexOf(statOf(t))); };
    std::stable_sort(out.begin(), out.end(), [&](const QString& a, const QString& b) { return rank(a) < rank(b); });
    return out;
}

// A base that stands for the type: its highest one with a picture no type before it has (wands, rods, scepters and canes share
// theirs).
QString NewItemWizard::pictureOf(const QString& type) {
    if (const auto known = pictures_.find(type); known != pictures_.end()) return known->second;
    std::vector<std::pair<int, QString>> bases;
    for (const auto& b : list(data_.gearTypes[ss(type)], "bases")) bases.emplace_back(-b.value("level", 0), qs(b.value("name", "")));
    std::stable_sort(bases.begin(), bases.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    QString out = bases.empty() ? QString() : bases.front().second;
    for (const auto& [level, name] : bases)
        if (const QPixmap picture = gearImage(ss(name)); !picture.isNull() && picturesUsed_.insert(picture.cacheKey()).second) {
            out = name;
            break;
        }
    return pictures_[type] = out;
}

// The bases of `types`, the highest level first. Armour types are told apart by the page's Armor / Evasion / Energy Shield
// filter, the others by their small pictures.
void NewItemWizard::fillBases(const QStringList& types) {
    struct Base {
        int level;
        GearPicker::Choice choice;
    };
    std::vector<Base> found;
    std::vector<GearPicker::Group> groups;
    const bool armour = std::all_of(types.begin(), types.end(), [](const QString& t) { return !statOf(t).isEmpty(); });
    for (const QString& type : types) {
        const nlohmann::json& of = data_.gearTypes[ss(type)];
        if (!armour) groups.push_back({type, lang::name(type), pictureOf(type)});
        for (const auto& b : list(of, "bases")) {
            const std::string name = b.value("name", "");
            found.push_back({b.value("level", 0),
                             {qs(name), {{"slot", ss(craftSlotForType(type, of))}, {"name", name},
                                         {"craft", {{"kind", "crafted"}, {"type", ss(type)}, {"base", name}, {"ilvl", 100}}}},
                              armour ? QString() : type, statOf(type), &list(b, "lines"), {}}});
        }
    }
    std::stable_sort(found.begin(), found.end(), [](const Base& a, const Base& b) { return a.level > b.level; });
    std::vector<GearPicker::Choice> choices;
    for (Base& b : found) choices.push_back(std::move(b.choice));
    bases_->setChoices(std::move(choices), groups, true, kBaseTile);
}

// The limbs' tiles; `current` framed.
void NewItemWizard::fillLimbs(const QStringList& limbs, const QString& current) {
    limbs_ = limbs;
    std::vector<std::pair<QString, ItemTile*>> tiles;
    for (const QString& limb : limbs) {
        ItemTile* tile = pictureTile("vorax", limb, lang::name(limb), kSlotTile, 1.0, 2);
        tile->setSelected(limb == current);
        connect(tile, &ItemTile::clicked, this, [this, limb] { chooseItem(limb); });
        connect(tile, &ItemTile::hovered, this, [this, limb, tile] {
            const nlohmann::json item = {{"slot", ss(craftSlotForType(limb, {}))}, {"name", ss(limb)}, {"craft", {{"kind", "vorax"}, {"type", ss(limb)}}}};
            popup_->showCard(inLanguage(cardFor_(item)), QRect(tile->mapToGlobal(QPoint(0, 0)), tile->size()));
        });
        connect(tile, &ItemTile::left, popup_, &QWidget::hide);
        tiles.emplace_back(limb, tile);
    }
    limbPage_->layout()->addWidget(picturePage(tiles, 5));
}

// Every legendary, by slot as the small pictures over them (by name within one).
void NewItemWizard::fillLegendaries() {
    std::map<std::string, std::pair<QString, QString>> typeOf;   // gear type and slot by slug; the slates among the legendaries have none
    for (auto it = data_.gearTypes.begin(); it != data_.gearTypes.end(); ++it) {
        if (it.key().starts_with("_")) continue;
        const std::pair<QString, QString> type{qs(it.key()), slotOf(qs(it.key()))};
        for (const auto& slug : list(*it, "legendaries")) typeOf.emplace(slug.get<std::string>(), type);
    }
    std::vector<GearPicker::Group> groups;
    std::vector<GearPicker::Choice> choices;
    for (const Slot& s : slots_) {
        groups.push_back({s.label, shown(s.label), s.picture});
        for (auto it = data_.legendaries.begin(); it != data_.legendaries.end(); ++it) {
            const auto type = it->is_object() ? typeOf.find(it->value("slug", "")) : typeOf.end();
            if (type == typeOf.end() || type->second.second != s.label) continue;
            const auto variants = it->find("variants");
            choices.push_back({qs(it.key()), {{"slot", ss(s.craftSlot)}, {"name", it.key()}, {"craft", {{"kind", "legendary"}, {"legendary", {{"name", it.key()}}}}}},
                               s.label, statOf(type->second.first), variants == it->end() ? nullptr : &*variants, {}});
        }
    }
    legendaries_->setChoices(std::move(choices), groups, false, kLegendaryTile);
}

void NewItemWizard::open(Page page) {
    popup_->hide();
    pages_->setCurrentIndex(page);
    back_->setVisible(page != Kinds && !changing_);
    if (GearPicker* p = picker()) p->focusSearch();
}

NewItemWizard::Page NewItemWizard::before() const {
    switch (pages_->currentIndex()) {
    case Bases: return baseSlot_ == "Weapon" ? WeaponTypes : Slots;
    case WeaponTypes: return Slots;
    default: return Kinds;
    }
}

bool NewItemWizard::goBack() {
    if (changing_ || pages_->currentIndex() == Kinds) return false;
    open(before());
    return true;
}

void NewItemWizard::showEvent(QShowEvent* e) {
    QDialog::showEvent(e);
    if (GearPicker* p = picker()) p->focusSearch();
}

void NewItemWizard::take(const nlohmann::json& item) {
    popup_->hide();
    chosen_ = item;
    accept();
}

void NewItemWizard::showBases(const QStringList& types, const QString& type, const QString& base) {
    changing_ = true;
    setWindowTitle(tr("Change base"));
    if (data_.vorax.contains(ss(type))) {
        QStringList limbs = types;   // the plain limb first
        std::stable_sort(limbs.begin(), limbs.end(), [](const QString& a, const QString& b) { return !a.contains("Aberrant") && b.contains("Aberrant"); });
        fillLimbs(limbs, base);
        open(Limbs);
        return;
    }
    baseSlot_ = slotOf(type);
    fillBases(types);
    open(Bases);
    chooseType(type);
    bases_->mark(base);
}

QString NewItemWizard::craftSlot() const { return chosen_.is_null() ? QString() : qs(chosen_.value("slot", "")); }

QStringList NewItemWizard::kindNames() { return {"Crafted Item", "Vorax Crafting", "Legendary"}; }

bool NewItemWizard::chooseKind(const QString& kind) {
    const auto at = kindNames().indexOf(kind);
    if (at < 0) return false;
    if (at == 1 && limbs_.isEmpty()) {
        QStringList limbs;   // head to waist, each Aberrant one after its plain one
        for (const char* part : {"Head", "Chest", "Hands", "Legs", "Waist", "Neck", "Digits"})
            for (const char* limb : {"Vorax Limb: ", "Vorax Aberrant Limb: "})
                if (data_.vorax.contains(std::string(limb) + part)) limbs << QString(limb) + part;
        fillLimbs(limbs);
    }
    if (at == 2 && legendaries_->groups().isEmpty()) fillLegendaries();
    open(at == 0 ? Slots : at == 1 ? Limbs : Legendaries);
    return true;
}

QStringList NewItemWizard::slotNames() const {
    QStringList out;
    for (const Slot& s : slots_) out << s.label;
    return out;
}

bool NewItemWizard::chooseSlot(const QString& label) {
    if (pages_->currentIndex() == Legendaries) return legendaries_->setGroup(label);
    if (!slotNames().contains(label)) return false;
    // The slot left with Back is opened again as it was.
    if (label != baseSlot_) {
        baseSlot_ = label;
        fillBases(typesOf(label));
    }
    open(label == "Weapon" ? WeaponTypes : Bases);
    return true;
}

QStringList NewItemWizard::typeNames() const {
    return bases_->groups();
}

bool NewItemWizard::chooseType(const QString& type) {
    if (baseSlot_.isEmpty()) return false;
    if (!bases_->groups().contains(type)) return bases_->hasStats() && !statOf(type).isEmpty() && bases_->setStat(statOf(type));
    if (pages_->currentIndex() == WeaponTypes) {
        if (type != bases_->group()) bases_->setSearch({});   // a new choice starts afresh; the same one is as it was left
        bases_->setGroup(type);
        open(Bases);
        return true;
    }
    return bases_->setGroup(type);
}

bool NewItemWizard::chooseStat(const QString& stat) { return picker() && picker()->setStat(stat); }

QStringList NewItemWizard::itemNames() const {
    if (pages_->currentIndex() == Limbs) return limbs_;
    return picker() ? picker()->shown() : QStringList();
}

void NewItemWizard::searchItems(const QString& text) {
    if (picker()) picker()->setSearch(text);
}

bool NewItemWizard::chooseItem(const QString& name) {
    if (pages_->currentIndex() != Limbs) return picker() && picker()->pick(name);
    if (!limbs_.contains(name)) return false;
    take({{"slot", ss(craftSlotForType(name, {}))}, {"name", ss(name)}, {"craft", {{"kind", "vorax"}, {"type", ss(name)}}}});
    return true;
}

QWidget* NewItemWizard::page() const { return pages_->currentWidget(); }

GearPicker* NewItemWizard::picker() const {
    return pages_->currentIndex() == Bases ? bases_ : pages_->currentIndex() == Legendaries ? legendaries_ : nullptr;
}
