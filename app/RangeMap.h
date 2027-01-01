#pragma once

#include <QFont>
#include <QRectF>

class QPainter;

// The map seen from above that the Config tab's Position box and the Sheet's Area tab draw on: a square panel, faint
// labelled circles every few metres round its middle, and a ruler under it.
namespace rangemap {

inline constexpr int kRuler = 34;   // height of the ruler under the square

// How a map is laid out: the square it is drawn in, and how many metres it shows from its middle.
struct Scale {
    QRectF square;
    double range = 25.0;
    QFont font;
    double pixelsPerMetre() const { return (square.width() / 2.0 - 14.0) / range; }
    double step() const { return range <= 6.0 ? 1.0 : range <= 30.0 ? 5.0 : range <= 60.0 ? 10.0 : 50.0; }   // metres between circles
    QFont small() const;
};

void panel(QPainter& p, const Scale& s, bool focus = false);
void circles(QPainter& p, const Scale& s);   // the cross and the faint circles; clip to the square first
void ruler(QPainter& p, const Scale& s);

inline constexpr double kDummyMetres = 0.9;   // the dummy's base
void dummy(QPainter& p, const QPointF& c, double pixelsPerMetre);
void player(QPainter& p, const QPointF& at, double angle, const QColor& colour);   // angle: where it looks, in radians, down the screen

} // namespace rangemap
