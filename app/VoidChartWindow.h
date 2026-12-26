#pragma once

#include "tob/VoidChart.h"

#include <QDialog>
#include <QPixmap>
#include <QWidget>

#include <map>
#include <optional>
#include <vector>

class QFrame;
class QLabel;
class QListWidget;
class QPushButton;
class QVBoxLayout;

// A constellation's name as shown: "Vorax"; in another language the game's own, without its "Talent Constellation".
QString constellationName(const std::string& name);

// One constellation's tree, as the game draws it: a click activates a node with the ones that lead to it, or takes an active
// one off with what only it linked. Pointing at a node shows its lines.
class VoidChartBoard : public QWidget {
    Q_OBJECT

public:
    explicit VoidChartBoard(const tob::VoidChart& chart, QWidget* parent = nullptr);
    ~VoidChartBoard() override;
    void show(int constellation, const tob::VoidChart::Nodes& active);
    QPoint centreOf(int id) const;   // where a node is drawn, for the checks
    QSize sizeHint() const override { return {620, 620}; }
    QSize minimumSizeHint() const override { return {320, 320}; }

signals:
    void clicked(int id);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    QTransform fit() const;   // the tree's coordinates to the widget's
    int nodeAt(const QPointF& at) const;
    void showCard(int id, const QPoint& global);
    const QPixmap& picture(const tob::VoidChart::Node& node, int size, bool bright);

    const tob::VoidChart& chart_;
    int constellation_ = 0;
    tob::VoidChart::Nodes active_;
    tob::VoidChart::Nodes way_;   // what a click on the hovered node would activate, or take off
    int hovered_ = 0;
    std::map<std::pair<std::string, int>, QPixmap> pictures_;
    QFrame* card_ = nullptr;
    QVBoxLayout* cardLines_ = nullptr;
};

// The Void Chart (owner, 2026-12-26): its constellations in a list, one shown at a time. Not the build's: the Netherrealm tab keeps
// it with its map, and fills it from the game's log.
class VoidChartWindow : public QDialog {
    Q_OBJECT

public:
    explicit VoidChartWindow(const tob::VoidChart& chart, QWidget* parent = nullptr);
    void setActive(const tob::VoidChart::Nodes& active, bool fromLog = false);   // `fromLog`: read, so maybe not all of it
    const tob::VoidChart::Nodes& active() const { return active_; }
    void click(int id);
    void showConstellation(int index);
    VoidChartBoard* board() const { return board_; }
    QString spent() const;   // "Star Talents 12 / 92, ..." for the checks

signals:
    void changed();

private:
    void refresh();
    void restyle();

    const tob::VoidChart& chart_;
    tob::VoidChart::Nodes active_;
    bool fromLog_ = false;
    QListWidget* list_;
    VoidChartBoard* board_;
    QLabel* spent_;
    QLabel* hint_;
    QPushButton* clearOne_;
    QPushButton* clearAll_;
};
