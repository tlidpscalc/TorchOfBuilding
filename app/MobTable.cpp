#include "MobTable.h"

#include "Theme.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>

MobTable::MobTable(QWidget* parent) : QWidget(parent) {
    setObjectName("netherrealmMobs");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* head = new QHBoxLayout;
    title_ = new QLabel(tr("DPS by monster"));
    title_->setToolTip(tr("Your DPS on the map against each kind of monster, with the game's damage cap.\n"
                          "Rare monsters and bosses are Elites. Resistances and Armor are the same for all of them."));
    head->addWidget(title_, 1);
    add_ = new QPushButton(tr("Add activity"));
    add_->setObjectName("netherrealmAddActivity");
    head->addWidget(add_);
    layout->addLayout(head);
    table_ = new QTableWidget(0, 6);
    table_->setObjectName("netherrealmMobTable");
    table_->setHorizontalHeaderLabels({tr("Monsters"), tr("Normal"), tr("Magic"), tr("Rare"), tr("Boss"), ""});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Fixed);
    table_->horizontalHeader()->setMinimumSectionSize(20);
    table_->setColumnWidth(5, 24);
    table_->horizontalHeaderItem(0)->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    for (int c = 1; c < 5; ++c) table_->horizontalHeaderItem(c)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    table_->verticalHeader()->setVisible(false);
    table_->setShowGrid(false);
    table_->setFrameShape(QFrame::NoFrame);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionMode(QAbstractItemView::NoSelection);
    table_->setFocusPolicy(Qt::NoFocus);
    table_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);   // the page scrolls
    table_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layout->addWidget(table_);
    theme::onChange(this, [this] { title_->setStyleSheet("font-weight: bold; color: " + theme::css(theme::current().heading) + ";"); });
    title_->setStyleSheet("font-weight: bold; color: " + theme::css(theme::current().heading) + ";");
}

void MobTable::clear() { table_->setRowCount(0); }

void MobTable::show(const std::vector<Row>& rows, const std::vector<tob::MapReport::Mobs>& mobs, double town, const std::function<QString(double)>& number) {
    const theme::Tokens& t = theme::current();
    table_->setRowCount(0);
    if (rows.size() != mobs.size()) return;
    auto percent = [](double share) { return QString::number(share * 100.0, 'f', 1) + "%"; };
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const int r = table_->rowCount();
        table_->insertRow(r);
        auto* name = new QTableWidgetItem(rows[i].name);
        name->setToolTip(rows[i].why.join("\n"));
        table_->setItem(r, 0, name);
        for (int c = 0; c < 4; ++c) {
            const double dps = mobs[i].dps[c], native = mobs[0].dps[c];
            auto* cell = new QTableWidgetItem(town > 0.0 ? number(dps) : QString(QChar(0x2013)));
            cell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            QStringList tip;
            if (town > 0.0) tip << tr("%1 of your DPS in town").arg(percent(dps / town));
            if (i > 0 && native > 0.0 && std::abs(dps / native - 1.0) > 5e-4) tip << tr("%1 of your DPS against the map's own monsters").arg(percent(dps / native));
            if (mobs[i].uncapped[c] > dps * 1.0005) tip << tr("%1 without the damage cap").arg(number(mobs[i].uncapped[c]));
            cell->setToolTip((tip + rows[i].why).join("\n"));
            // An activity against the map's own monsters.
            const double by = i > 0 && native > 0.0 ? dps / native - 1.0 : 0.0;
            cell->setForeground(by < -5e-4 ? t.loss : by > 5e-4 ? t.gain : t.textStrong);
            table_->setItem(r, c + 1, cell);
        }
        if (rows[i].added) {
            auto* cross = new QToolButton;
            cross->setText(QString(QChar(0x00D7)));
            cross->setAutoRaise(true);
            cross->setStyleSheet("QToolButton { color: " + theme::css(t.muted) + "; background: transparent; border: none; }"
                                 "QToolButton:hover { color: " + theme::css(t.textStrong) + "; }");
            cross->setToolTip(tr("Take this activity off"));
            connect(cross, &QToolButton::clicked, this, [this, key = rows[i].activity] { emit removed(key); }, Qt::QueuedConnection);   // the row goes
            table_->setCellWidget(r, 5, cross);
        }
    }
    int height = table_->horizontalHeader()->sizeHint().height() + 2;
    for (int r = 0; r < table_->rowCount(); ++r) height += table_->rowHeight(r);
    table_->setFixedHeight(height);
}

QStringList MobTable::rows() const {
    QStringList out;
    for (int r = 0; r < table_->rowCount(); ++r) {
        QStringList cells;
        for (int c = 0; c < 5; ++c) cells << table_->item(r, c)->text();
        out << cells.join(" | ");
    }
    return out;
}
