#pragma once

#include "GearView.h"

#include <QPointer>

#include <functional>
#include <vector>

#include <nlohmann/json.hpp>

class QLineEdit;
class QPushButton;
class QScrollArea;

// A page of the New item window with many items (owner, 2027-01-02: pictures, few words, little scrolling): a search box, the
// Armor / Evasion / Energy Shield filter where the items differ in it, a row of small pictures (the slots, or the weapon
// types) and the items' tiles with their names, each with its card on hover. One click on a tile picks it. A page left and opened again is as
// it was.
class GearPicker : public QWidget {
    Q_OBJECT

public:
    struct Choice {
        QString name;            // English
        nlohmann::json item;     // what the crafting window opens on
        QString group;           // the small picture it is under
        QString stat;            // "STR", "DEX" or "INT"; empty for other gear
        const nlohmann::json* lines = nullptr;   // what the search reads beside its name
        QString text;            // the same as one text, made on the first search
    };
    struct Group {
        QString key, label, picture;
    };
    using CardFor = std::function<ItemCard(const nlohmann::json& item)>;
    GearPicker(CardFor cardFor, ItemCardPopup* popup, QWidget* parent = nullptr);

    // alwaysOne: one group is always chosen (weapon types); otherwise a second click on it shows everything again.
    void setChoices(std::vector<Choice> choices, const std::vector<Group>& groups, bool alwaysOne, QSize tile);
    bool setGroup(const QString& key);
    QString group() const { return group_; }
    QStringList groups() const { return groupKeys_; }
    bool setStat(const QString& stat);   // empty: all; false where the items have no such filter now
    bool hasStats() const { return stats_; }
    void setSearch(const QString& text);
    void focusSearch();
    QStringList shown() const;   // the names the grid shows, in its order
    bool pick(const QString& name);   // as a click on it
    bool mark(const QString& name);   // frames it and scrolls to it
    QScrollArea* scroll() const { return scroll_; }

signals:
    void picked(const nlohmann::json& item);

private:
    void pickAt(int index);
    void markAt(int index);
    void chooseGroup(const QString& key);   // a click on a small picture
    void filter();
    bool matches(Choice& c, const QStringList& words) const;
    void showCard(int index);

    CardFor cardFor_;
    QPointer<ItemCardPopup> popup_;
    std::vector<Choice> choices_;
    QStringList groupKeys_;
    QString group_, stat_;
    bool alwaysOne_ = false;
    bool filling_ = false;
    bool stats_ = false;

    QLineEdit* search_;
    std::vector<QPushButton*> statButtons_;
    TileGrid* strip_;
    TileGrid* grid_;
    QScrollArea* scroll_;
};
