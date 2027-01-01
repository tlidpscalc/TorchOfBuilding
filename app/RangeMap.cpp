#include "RangeMap.h"

#include "PositionBox.h"
#include "Theme.h"

#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rangemap {

QFont Scale::small() const {
    QFont f = font;
    f.setPointSizeF(std::max(7.0, font.pointSizeF() - 1.0));
    return f;
}

void panel(QPainter& p, const Scale& s, bool focus) {
    const theme::Tokens& t = theme::current();
    p.setPen(QPen(focus ? t.gold : t.border, 1));
    p.setBrush(t.base);
    p.drawRoundedRect(s.square, theme::radiusSmall(), theme::radiusSmall());
}

void circles(QPainter& p, const Scale& s) {
    const theme::Tokens& t = theme::current();
    const QPointF c = s.square.center();
    const double ppm = s.pixelsPerMetre();
    QColor faint = t.muted;
    faint.setAlpha(90);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(faint, 1, Qt::DotLine));
    p.drawLine(QPointF(s.square.left(), c.y()), QPointF(s.square.right(), c.y()));
    p.drawLine(QPointF(c.x(), s.square.top()), QPointF(c.x(), s.square.bottom()));
    p.setFont(s.small());
    for (double m = s.step(); m <= std::max(s.range, 25.0) && m * ppm <= s.square.width(); m += s.step()) {   // past the range: seen in the corners
        p.setPen(QPen(faint, 1, Qt::DashLine));
        p.drawEllipse(c, m * ppm, m * ppm);
        if (m > s.range) continue;
        p.setPen(t.muted);
        p.drawText(QRectF(c.x() + 4, c.y() - m * ppm, 60, 16), Qt::AlignLeft | Qt::AlignVCenter, PositionBox::tr("%1 m").arg(m));
    }
}

// A tick every fifth of a step, longer and numbered every step, the metres counted from the middle both ways.
void ruler(QPainter& p, const Scale& s) {
    const theme::Tokens& t = theme::current();
    const double y = s.square.bottom() + 5, cx = s.square.center().x(), ppm = s.pixelsPerMetre(), tick = s.step() / 5.0;
    p.setFont(s.small());
    p.setPen(QPen(t.muted, 1));
    p.drawLine(QPointF(cx - s.range * ppm, y), QPointF(cx + s.range * ppm, y));
    const int most = static_cast<int>(std::floor(s.range / tick + 1e-9));
    for (int i = -most; i <= most; ++i) {
        const double x = cx + i * tick * ppm;
        const bool numbered = i % 5 == 0;
        p.setPen(QPen(numbered ? t.text : t.muted, 1));
        p.drawLine(QPointF(x, y), QPointF(x, y + (numbered ? 9 : 5)));
        if (numbered)
            p.drawText(QRectF(x - 24, y + 10, 48, 14), Qt::AlignCenter,
                       i == 0 ? PositionBox::tr("%1 m").arg(0) : QString::number(std::abs(i * tick)));
    }
}

// The training dummy from above: its spiked base, the base's lit ring, and its two fists.
void dummy(QPainter& p, const QPointF& c, double pixelsPerMetre) {
    const double r = std::max(17.0, kDummyMetres * pixelsPerMetre);   // the base is about 0.9 m
    QPainterPath base;
    for (int i = 0; i < 16; ++i) {
        const double a = i * std::numbers::pi / 8.0, reach = i % 2 == 0 ? r : r * 0.72;
        const QPointF at = c + QPointF(std::cos(a), std::sin(a)) * reach;
        if (i == 0) base.moveTo(at);
        else base.lineTo(at);
    }
    base.closeSubpath();
    p.setPen(QPen(QColor(30, 22, 24), 1));
    p.setBrush(QColor(96, 24, 28));
    p.drawPath(base);
    p.setPen(QPen(QColor(90, 225, 235), std::max(1.5, r * 0.07)));
    p.setBrush(QColor(52, 20, 24));
    p.drawEllipse(c, r * 0.58, r * 0.58);
    p.setPen(QPen(QColor(60, 10, 12), 1));
    p.setBrush(QColor(196, 40, 38));
    for (const double side : {-1.0, 1.0}) p.drawEllipse(c + QPointF(side * r * 0.46, r * 0.14), r * 0.24, r * 0.24);
    p.drawEllipse(c, r * 0.36, r * 0.36);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(225, 225, 230));
    p.drawEllipse(c, r * 0.12, r * 0.12);
}

// The player: a gold disc pointing at the dummy.
void player(QPainter& p, const QPointF& at, double angle, const QColor& colour) {
    const theme::Tokens& t = theme::current();
    auto polar = [&](double turn, double reach) { return at + QPointF(std::cos(angle + turn), std::sin(angle + turn)) * reach; };
    p.setPen(QPen(t.window, 1.5));
    p.setBrush(colour);
    p.drawPolygon(QPolygonF({polar(0.0, 15.0), polar(0.75, 9.0), polar(-0.75, 9.0)}));
    p.drawEllipse(at, 8.5, 8.5);
    p.setPen(Qt::NoPen);
    p.setBrush(t.goldText);
    p.drawEllipse(at, 3.0, 3.0);
}

} // namespace rangemap
