#pragma once

#include "RangeMap.h"

#include <QFrame>
#include <QStringList>

#include <optional>
#include <utility>
#include <vector>

class QLabel;
class QLineEdit;
class QPushButton;
class QTimer;
class QToolButton;

// Where the player stands around the dummy: metres away, and the direction in degrees (0 = right, 90 = up).
struct PlayerPosition {
    double metres = 4.0;
    double angle = 30.0;
};

// The map of the Config tab's Position box, seen from above: the dummy in the middle with the game's 4 m (green) and
// 6 m (red) rings, a circle every 5 m and a ruler under it, out to 25 m. Click or drag moves the player; the arrow keys
// move it 0.1 m (1 m with Shift); the wheel with Ctrl zooms.
class PositionMap : public QWidget {
    Q_OBJECT

public:
    static constexpr double kMaxMetres = 25.0;

    explicit PositionMap(QWidget* parent = nullptr);
    void setPosition(const PlayerPosition& p, bool set);   // set: chosen by the user, else drawn faintly
    PlayerPosition position() const { return position_; }
    void setRange(double metres);   // how far the map shows
    double range() const { return range_; }
    QPointF pointOf(const PlayerPosition& p) const;   // on the widget

signals:
    void moved(const PlayerPosition& p);    // while dragging
    void placed(const PlayerPosition& p);   // let go, or a key
    void zoomed(int steps);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    QRectF area() const;          // the square the map is drawn in, above the ruler
    rangemap::Scale scale() const;
    double pixelsPerMetre() const;
    void moveTo(const QPointF& widgetPoint);
    void drawRings(QPainter& p) const;
    void drawRuler(QPainter& p) const;
    void drawPlayer(QPainter& p) const;

    PlayerPosition position_;
    bool set_ = false;
    bool dragging_ = false;
    double range_ = kMaxMetres;
    QTimer* keyTimer_ = nullptr;   // a run of arrow keys counts as one move
};

// The Config tab's Position box (owner, 2026-12-09): the map, and beside it the distance, what it means (Nearby, in
// Proximity, Distant), the zoom and a reset. Skills that read the distance use it (Config "metres from the dummy").
class PositionBox : public QFrame {
    Q_OBJECT

public:
    explicit PositionBox(QWidget* parent = nullptr);
    // The build's own position (nullopt: none), the metres the calculation assumes without one, and whether the distance
    // changes this build's DPS (nullopt: not worked out yet).
    void show(const std::optional<PlayerPosition>& set, double assumedMetres, std::optional<bool> matters);
    PositionMap* map() const { return map_; }
    QStringList words() const;   // what the tab's search finds it by

signals:
    void edited(const std::optional<PlayerPosition>& p);   // nullopt: reset

private:
    void describe(const PlayerPosition& p, bool set);
    void setRange(double metres);

    PositionMap* map_ = nullptr;
    QLineEdit* metres_ = nullptr;
    QToolButton* reset_ = nullptr;
    QLabel* state_ = nullptr;
    QLabel* note_ = nullptr;
    std::vector<std::pair<double, QPushButton*>> ranges_;
};
