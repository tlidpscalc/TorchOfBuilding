#include "GearPicker.h"

#include "GameImages.h"
#include "Lang.h"
#include "PricelessLook.h"

#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>

#include <algorithm>
#include <array>

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

// What each main stat gives (owner): STR Armor, DEX Evasion, INT Energy Shield.
constexpr std::array<std::pair<const char*, const char*>, 3> kStats = {
    {{"STR", QT_TRANSLATE_NOOP("GearPicker", "Armor")}, {"DEX", QT_TRANSLATE_NOOP("GearPicker", "Evasion")}, {"INT", QT_TRANSLATE_NOOP("GearPicker", "Energy Shield")}}};

constexpr QSize kSmallTile(98, 66);

// Every text in `json` in the app's language, for the search box; nothing in English (its own text is searched too).
QString searchable(const nlohmann::json& json) {
    if (lang::english()) return {};
    if (json.is_string()) return " " + lang::line(qs(json.get<std::string>()).replace(" | ", "\n"));
    QString out;
    if (json.is_structured())
        for (const auto& part : json) out += searchable(part);
    return out;
}

// Rare bases are grey (uncrafted); legendaries and limbs keep their colours.
QString colourOf(const GearPicker::Choice& c) {
    static const QStringList ultimate = {"Pantheon's Elegy", "Eternity", "Lone Walker's Boots"};
    const std::string kind = c.item["craft"].value("kind", "");
    return kind == "vorax" ? "vorax" : kind == "crafted" ? "base" : ultimate.contains(c.name) ? "ultimate" : "legendary";
}

} // namespace

GearPicker::GearPicker(CardFor cardFor, ItemCardPopup* popup, QWidget* parent)
    : QWidget(parent), cardFor_(std::move(cardFor)), popup_(popup) {
    auto* page = new QVBoxLayout(this);
    page->setContentsMargins(0, 0, 0, 0);
    auto* top = new QHBoxLayout;
    search_ = new QLineEdit;
    search_->setPlaceholderText(tr("Name or affix"));
    search_->setClearButtonEnabled(true);
    top->addWidget(search_, 1);
    for (const auto& [stat, label] : kStats) {
        auto* b = new QPushButton(tr(label));
        b->setCheckable(true);
        b->setAutoDefault(false);
        statButtons_.push_back(b);
        top->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, stat = QString(stat)](bool on) { setStat(on ? stat : QString()); });
    }
    page->addLayout(top);
    strip_ = new TileGrid;
    strip_->setTileSize(kSmallTile);
    page->addWidget(strip_);
    grid_ = new TileGrid;
    scroll_ = new QScrollArea;
    scroll_->setWidget(grid_);
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    page->addWidget(scroll_, 1);
    connect(search_, &QLineEdit::textChanged, this, [this] {
        if (!filling_) filter();
    });
    // Enter takes the item once the search has left only one.
    connect(search_, &QLineEdit::returnPressed, this, [this] {
        if (const QStringList left = shown(); left.size() == 1) pick(left.front());
    });
    connect(scroll_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
        if (popup_) popup_->hide();
    });
}

void GearPicker::setChoices(std::vector<Choice> choices, const std::vector<Group>& groups, bool alwaysOne, QSize size) {
    filling_ = true;
    grid_->setTileSize(size);
    choices_ = std::move(choices);
    alwaysOne_ = alwaysOne;
    groupKeys_.clear();
    group_.clear();
    stat_.clear();
    std::vector<ItemTile*> small, tiles;
    for (const Group& g : groups) {
        groupKeys_ << g.key;
        auto* tile = new ItemTile;
        tile->setDraggable(false);   // nothing to drop it on here
        tile->setItem(groupKeys_.size(), "base", gearImage(g.picture.toStdString()), g.label);
        tile->setCaption(g.label);
        connect(tile, &ItemTile::clicked, this, [this, key = g.key] { chooseGroup(key); });
        small.push_back(tile);
    }
    strip_->setTiles(small);
    strip_->setVisible(small.size() > 1);
    for (int i = 0; i < static_cast<int>(choices_.size()); ++i) {
        auto* tile = new ItemTile;
        tile->setDraggable(false);
        const QString name = lang::name(choices_[i].name);
        tile->setItem(i + 1, colourOf(choices_[i]), {}, name, priceless::is(choices_[i].item));
        tile->setPictureLater([name = choices_[i].name.toStdString()] { return gearImage(name); });
        tile->setAccessibleName(name);
        tile->setCaption(name, 2);   // owner, 2027-01-02
        connect(tile, &ItemTile::clicked, this, [this, i] { pickAt(i); });
        connect(tile, &ItemTile::hovered, this, [this, i] { showCard(i); });
        connect(tile, &ItemTile::left, this, [this] {
            if (popup_) popup_->hide();
        });
        tiles.push_back(tile);
    }
    grid_->setTiles(tiles);
    if (alwaysOne_ && !groupKeys_.isEmpty()) group_ = groupKeys_.front();
    search_->clear();
    filling_ = false;
    filter();
}

bool GearPicker::matches(Choice& c, const QStringList& words) const {
    if (!group_.isEmpty() && c.group != group_) return false;
    if (stats_ && !stat_.isEmpty() && c.stat != stat_) return false;
    if (words.isEmpty()) return true;
    if (c.text.isEmpty()) {
        c.text = c.name + " " + lang::name(c.name);
        if (c.lines) c.text += " " + qs(c.lines->dump()) + searchable(*c.lines);
    }
    return std::all_of(words.begin(), words.end(), [&](const QString& w) { return c.text.contains(w, Qt::CaseInsensitive); });
}

// Shows the tiles that fit the group, the stat and every word typed, from the top.
void GearPicker::filter() {
    if (popup_) popup_->hide();
    QStringList stats;
    for (const Choice& c : choices_)
        if (group_.isEmpty() || c.group == group_) stats << c.stat;
    stats.removeDuplicates();
    stats_ = stats.size() > 1 && !stats.contains(QString());
    for (std::size_t i = 0; i < kStats.size(); ++i) {
        statButtons_[i]->setVisible(stats_);
        statButtons_[i]->setChecked(stat_ == kStats[i].first);
    }
    for (int i = 0; i < groupKeys_.size(); ++i) strip_->tiles()[i]->setSelected(groupKeys_[i] == group_);
    const QStringList words = search_->text().split(' ', Qt::SkipEmptyParts);
    std::vector<bool> show(choices_.size());
    for (std::size_t i = 0; i < choices_.size(); ++i) show[i] = matches(choices_[i], words);
    grid_->showOnly(show);
    scroll_->verticalScrollBar()->setValue(0);
}

bool GearPicker::setGroup(const QString& key) {
    if (key.isEmpty() ? alwaysOne_ : !groupKeys_.contains(key)) return false;
    if (key == group_) return true;
    group_ = key;
    filter();
    return true;
}

void GearPicker::chooseGroup(const QString& key) { setGroup(key == group_ && !alwaysOne_ ? QString() : key); }

bool GearPicker::setStat(const QString& stat) {
    if (!stats_) return false;
    stat_ = stat;
    filter();
    return true;
}

void GearPicker::setSearch(const QString& text) { search_->setText(text); }

void GearPicker::focusSearch() { search_->setFocus(); }

QStringList GearPicker::shown() const {
    QStringList out;
    for (std::size_t i = 0; i < choices_.size(); ++i)
        if (!grid_->tiles()[i]->isHidden()) out << choices_[i].name;
    return out;
}

void GearPicker::pickAt(int index) {
    markAt(index);
    const nlohmann::json item = choices_[index].item;
    emit picked(item);
}

bool GearPicker::pick(const QString& name) {
    for (int i = 0; i < static_cast<int>(choices_.size()); ++i)
        if (choices_[i].name == name && !grid_->tiles()[i]->isHidden()) {
            pickAt(i);
            return true;
        }
    return false;
}

// Two bases of one name (an old and a new one) are told apart by where they are.
void GearPicker::markAt(int index) {
    for (int i = 0; i < static_cast<int>(choices_.size()); ++i) grid_->tiles()[i]->setSelected(i == index);
    if (index >= 0) scroll_->ensureWidgetVisible(grid_->tiles()[index]);
}

bool GearPicker::mark(const QString& name) {
    int at = -1;
    for (int i = static_cast<int>(choices_.size()) - 1; i >= 0; --i)
        if (choices_[i].name == name && !grid_->tiles()[i]->isHidden()) at = i;
    markAt(at);
    return at >= 0;
}

void GearPicker::showCard(int index) {
    if (!popup_) return;
    const ItemTile* tile = grid_->tiles()[index];
    ItemCard card = cardFor_(choices_[index].item);
    if (choices_[index].item["craft"].value("kind", "") == "crafted") card.rarity = "base";
    popup_->showCard(inLanguage(card), QRect(tile->mapToGlobal(QPoint(0, 0)), tile->size()));
}
