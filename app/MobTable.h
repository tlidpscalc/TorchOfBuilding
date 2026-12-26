#pragma once

#include "tob/Netherrealm.h"

#include <QStringList>
#include <QWidget>

#include <functional>
#include <vector>

class QLabel;
class QPushButton;
class QTableWidget;

// The Netherrealm tab's DPS by monster (owner, 2026-12-26): a row for the map's own monsters ("Native") and one for each activity on it,
// a column a rank. An activity added by hand has a cross to take it off again.
class MobTable : public QWidget {
    Q_OBJECT

public:
    struct Row {
        QString name;         // as shown
        QString activity;     // its key; empty: the map's own monsters
        bool added = false;   // by hand
        QStringList why;      // what its own lines do, for the tooltip
    };
    explicit MobTable(QWidget* parent = nullptr);
    // `number`: how the tab writes a DPS.
    void show(const std::vector<Row>& rows, const std::vector<tob::MapReport::Mobs>& mobs, double town, const std::function<QString(double)>& number);
    void clear();
    QPushButton* addButton() const { return add_; }
    QStringList rows() const;   // "Native | 1.2B | ...", for the checks

signals:
    void removed(const QString& activity);

private:
    QLabel* title_;
    QTableWidget* table_;
    QPushButton* add_;
};
