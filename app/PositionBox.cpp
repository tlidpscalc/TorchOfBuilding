#include "PositionBox.h"

#include "tob/Constants.h"
#include "Theme.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace {

constexpr double kProximity = 4.0, kNearby = 6.0;   // the game's rings on the dummy (owner, 2026-12-09)
constexpr double kRanges[] = {10.0, 15.0, 25.0};
constexpr int kRuler = 34;   // height under the map

// The game's ring colours, dark enough to read on the theme's background.
QColor proximityColour() { return theme::readable(QColor(120, 205, 70), theme::current().base); }
QColor distantColour() { return theme::readable(QColor(90, 165, 235), theme::current().base); }
QColor nearbyColour() { return theme::readable(QColor(225, 70, 55), theme::current().base); }

double roundedMetres(double m) { return std::clamp(std::round(m * 10.0) / 10.0, 0.0, PositionMap::kMaxMetres); }

QString metresText(double m) { return PositionBox::tr("%1 m").arg(QString::number(m, 'f', 1)); }

} // namespace

// --- PositionMap -------------------------------------------------------------------------------------------------

PositionMap::PositionMap(QWidget* parent) : QWidget(parent) {
    setObjectName("positionMap");
    setFixedSize(430, 430 + kRuler);
    setFocusPolicy(Qt::ClickFocus);
    setCursor(Qt::CrossCursor);
    setAccessibleName(tr("Position map"));
    keyTimer_ = new QTimer(this);
    keyTimer_->setSingleShot(true);
    keyTimer_->setInterval(350);
    connect(keyTimer_, &QTimer::timeout, this, [this] { emit placed(position_); });
    theme::onChange(this, [this] { update(); });
}

void PositionMap::setPosition(const PlayerPosition& p, bool set) {
    if (dragging_ || keyTimer_->isActive()) return;   // being moved: a recalculation in between does not pull it back
    position_ = p;
    set_ = set;
    update();
}

void PositionMap::setRange(double metres) {
    range_ = metres;
    update();
}

QRectF PositionMap::area() const { return QRectF(0, 0, width(), height() - kRuler).adjusted(1, 1, -1, -1); }

double PositionMap::pixelsPerMetre() const { return (area().width() / 2.0 - 14.0) / range_; }

QPointF PositionMap::pointOf(const PlayerPosition& p) const {
    const double a = p.angle * std::numbers::pi / 180.0, r = p.metres * pixelsPerMetre();
    return area().center() + QPointF(std::cos(a) * r, -std::sin(a) * r);
}

void PositionMap::moveTo(const QPointF& at) {
    const QPointF d = at - area().center();
    const double px = std::hypot(d.x(), d.y());
    position_.metres = roundedMetres(px / pixelsPerMetre());
    if (px > 0.5) position_.angle = std::atan2(-d.y(), d.x()) * 180.0 / std::numbers::pi;
    set_ = true;
    update();
    emit moved(position_);
}

void PositionMap::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return QWidget::mousePressEvent(event);
    keyTimer_->stop();
    dragging_ = true;
    moveTo(event->position());
}

void PositionMap::mouseMoveEvent(QMouseEvent* event) {
    if (dragging_) moveTo(event->position());
}

void PositionMap::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !dragging_) return;
    dragging_ = false;
    emit placed(position_);
}

void PositionMap::keyPressEvent(QKeyEvent* event) {
    QPointF step;
    switch (event->key()) {
        case Qt::Key_Left: step = {-1, 0}; break;
        case Qt::Key_Right: step = {1, 0}; break;
        case Qt::Key_Up: step = {0, -1}; break;
        case Qt::Key_Down: step = {0, 1}; break;
        default: return QWidget::keyPressEvent(event);
    }
    const double metres = event->modifiers() & Qt::ShiftModifier ? 1.0 : 0.1;
    moveTo(pointOf(position_) + step * metres * pixelsPerMetre());
    keyTimer_->start();
}

// Ctrl + wheel zooms; the plain wheel scrolls the tab.
void PositionMap::wheelEvent(QWheelEvent* event) {
    if (!(event->modifiers() & Qt::ControlModifier) || event->angleDelta().y() == 0) return event->ignore();
    emit zoomed(event->angleDelta().y() > 0 ? -1 : 1);
    event->accept();
}

void PositionMap::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const theme::Tokens& t = theme::current();
    p.setPen(QPen(hasFocus() ? t.gold : t.border, 1));
    p.setBrush(t.base);
    p.drawRoundedRect(area(), theme::radiusSmall(), theme::radiusSmall());
    p.save();
    p.setClipRect(area());
    drawRings(p);
    drawDummy(p);
    drawPlayer(p);
    p.restore();
    drawRuler(p);
}

// A faint circle every 5 m, labelled, and the game's two rings.
void PositionMap::drawRings(QPainter& p) const {
    const theme::Tokens& t = theme::current();
    const QPointF c = area().center();
    const double ppm = pixelsPerMetre();
    QColor faint = t.muted;
    faint.setAlpha(90);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(faint, 1, Qt::DotLine));
    p.drawLine(QPointF(area().left(), c.y()), QPointF(area().right(), c.y()));
    p.drawLine(QPointF(c.x(), area().top()), QPointF(c.x(), area().bottom()));
    QFont small = font();
    small.setPointSizeF(std::max(7.0, font().pointSizeF() - 1.0));
    p.setFont(small);
    for (double m = 5.0; m <= kMaxMetres; m += 5.0) {
        p.setPen(QPen(faint, 1, Qt::DashLine));
        p.drawEllipse(c, m * ppm, m * ppm);
        if (m > range_) continue;
        p.setPen(t.muted);
        p.drawText(QRectF(c.x() + 4, c.y() - m * ppm, 60, 16), Qt::AlignLeft | Qt::AlignVCenter, PositionBox::tr("%1 m").arg(m));
    }
    for (const auto& [m, colour] : {std::pair{kNearby, nearbyColour()}, {kProximity, proximityColour()}}) {
        QColor fill = colour;
        fill.setAlpha(26);
        p.setPen(QPen(colour, 2));
        p.setBrush(fill);
        p.drawEllipse(c, m * ppm, m * ppm);
    }
}

// The ruler under the map: a tick every metre, longer and numbered every 5, the metres counted from the dummy both ways.
void PositionMap::drawRuler(QPainter& p) const {
    const theme::Tokens& t = theme::current();
    const double y = area().bottom() + 5, cx = area().center().x(), ppm = pixelsPerMetre();
    QFont small = font();
    small.setPointSizeF(std::max(7.0, font().pointSizeF() - 1.0));
    p.setFont(small);
    p.setPen(QPen(t.muted, 1));
    p.drawLine(QPointF(cx - range_ * ppm, y), QPointF(cx + range_ * ppm, y));
    for (int m = static_cast<int>(-range_); m <= range_; ++m) {
        const double x = cx + m * ppm;
        const bool five = m % 5 == 0;
        p.setPen(QPen(five ? t.text : t.muted, 1));
        p.drawLine(QPointF(x, y), QPointF(x, y + (five ? 9 : 5)));
        if (five) p.drawText(QRectF(x - 24, y + 10, 48, 14), Qt::AlignCenter, m == 0 ? PositionBox::tr("%1 m").arg(0) : QString::number(std::abs(m)));
    }
    // Where the player's distance falls on it, on the player's side.
    const double side = std::cos(position_.angle * std::numbers::pi / 180.0) < 0.0 ? -1.0 : 1.0;
    if (position_.metres <= range_) {
        const double x = cx + side * position_.metres * ppm;
        p.setPen(Qt::NoPen);
        p.setBrush(t.gold);
        p.drawPolygon(QPolygonF({QPointF(x, y), QPointF(x - 5, y - 7), QPointF(x + 5, y - 7)}));
    }
}

// The training dummy from above: its spiked base, the base's lit ring, and its two fists.
void PositionMap::drawDummy(QPainter& p) const {
    const QPointF c = area().center();
    const double r = std::max(17.0, 0.9 * pixelsPerMetre());   // the base is about 0.9 m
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

// The player: a gold disc pointing at the dummy, a line to it and the metres on the line.
void PositionMap::drawPlayer(QPainter& p) const {
    const theme::Tokens& t = theme::current();
    const QPointF c = area().center();
    PlayerPosition shown = position_;
    const bool off = shown.metres > range_;   // past the map: at its edge
    shown.metres = std::min(shown.metres, range_);
    const QPointF at = pointOf(shown);
    QColor colour = t.gold;
    colour.setAlpha(set_ ? 255 : 130);
    p.setPen(QPen(colour, 1.5, set_ ? Qt::SolidLine : Qt::DashLine));
    p.drawLine(c, at);
    const double a = std::atan2(c.y() - at.y(), c.x() - at.x());
    auto polar = [&](double angle, double reach) { return at + QPointF(std::cos(a + angle), std::sin(a + angle)) * reach; };
    p.setPen(QPen(t.window, 1.5));
    p.setBrush(colour);
    p.drawPolygon(QPolygonF({polar(0.0, 15.0), polar(0.75, 9.0), polar(-0.75, 9.0)}));
    p.drawEllipse(at, 8.5, 8.5);
    p.setPen(Qt::NoPen);
    p.setBrush(t.goldText);
    p.drawEllipse(at, 3.0, 3.0);
    const QString text = (off ? QString::fromUtf8("→ ") : QString()) + metresText(position_.metres);
    QFont bold = font();
    bold.setBold(true);
    p.setFont(bold);
    const QSizeF size = QFontMetricsF(bold).size(0, text) + QSizeF(10, 4);
    QRectF box(at + QPointF(-size.width() / 2, at.y() < c.y() ? -size.height() - 14 : 14), size);
    const QRectF inside = area().adjusted(4, 4, -4, -4);
    box.moveLeft(std::clamp(box.left(), inside.left(), inside.right() - box.width()));
    box.moveTop(std::clamp(box.top(), inside.top(), inside.bottom() - box.height()));
    QColor back = t.window;
    back.setAlpha(215);
    p.setBrush(back);
    p.drawRoundedRect(box, theme::radiusSmall(), theme::radiusSmall());
    p.setPen(t.textStrong);
    p.drawText(box, Qt::AlignCenter, text);
}

// --- PositionBox -------------------------------------------------------------------------------------------------

PositionBox::PositionBox(QWidget* parent) : QFrame(parent) {
    setObjectName("configBox");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 10);
    layout->setSpacing(0);
    auto* title = new QLabel(tr("Position"));
    title->setObjectName("configBoxTitle");
    layout->addWidget(title);
    auto* body = new QHBoxLayout;
    body->setContentsMargins(10, 10, 14, 0);
    body->setSpacing(18);
    layout->addLayout(body);
    map_ = new PositionMap;
    body->addWidget(map_, 0, Qt::AlignTop);

    auto* side = new QVBoxLayout;
    side->setSpacing(8);
    body->addLayout(side, 1);
    auto* hint = new QLabel(tr("Click or drag to choose where you stand. Once the map is clicked, the arrow keys move you "
                               "0.1 m (1 m with Shift)."));
    hint->setObjectName("configHint");
    hint->setWordWrap(true);
    side->addWidget(hint);
    auto* row = new QHBoxLayout;
    row->setSpacing(6);
    auto* label = new QLabel(tr("Distance to the dummy (m)"));
    label->setObjectName("configLabel");
    row->addWidget(label);
    metres_ = new QLineEdit;
    metres_->setObjectName("configValue");
    metres_->setFixedWidth(64);
    metres_->setAlignment(Qt::AlignCenter);
    row->addWidget(metres_);
    reset_ = new QToolButton;
    reset_->setObjectName("reset");
    reset_->setText(QString::fromUtf8("↺"));
    reset_->setToolTip(tr("Back to the app's own distance"));
    reset_->setCursor(Qt::PointingHandCursor);
    row->addWidget(reset_);
    row->addStretch(1);
    side->addLayout(row);
    state_ = new QLabel;
    state_->setObjectName("configLabel");
    state_->setWordWrap(true);
    state_->setTextFormat(Qt::RichText);
    side->addWidget(state_);
    note_ = new QLabel;
    note_->setObjectName("configHint");
    note_->setWordWrap(true);
    side->addWidget(note_);
    side->addSpacing(6);
    auto* zoom = new QHBoxLayout;
    zoom->setSpacing(0);
    auto* zoomLabel = new QLabel(tr("Map shows"));
    zoomLabel->setObjectName("configLabel");
    zoom->addWidget(zoomLabel);
    zoom->addSpacing(8);
    for (const double m : kRanges) {
        auto* b = new QPushButton(PositionBox::tr("%1 m").arg(m));
        b->setObjectName("segment");
        b->setCheckable(true);
        b->setFixedWidth(56);
        b->setCursor(Qt::PointingHandCursor);
        connect(b, &QPushButton::clicked, this, [this, m] { setRange(m); });
        zoom->addWidget(b);
        ranges_.emplace_back(m, b);
    }
    zoom->addStretch(1);
    side->addLayout(zoom);
    side->addStretch(1);
    setRange(kRanges[0]);   // 10 m to start (owner, 2026-12-09); show() zooms out for a player further away

    connect(map_, &PositionMap::moved, this, [this](const PlayerPosition& p) { describe(p, true); });
    connect(map_, &PositionMap::placed, this, [this](const PlayerPosition& p) { emit edited(p); });
    connect(map_, &PositionMap::zoomed, this, [this](int steps) {
        const auto at = std::ranges::find(kRanges, map_->range()) - std::begin(kRanges);
        setRange(kRanges[std::clamp<std::ptrdiff_t>(at + steps, 0, static_cast<std::ptrdiff_t>(std::size(kRanges)) - 1)]);
    });
    connect(reset_, &QToolButton::clicked, this, [this] { emit edited(std::nullopt); });
    connect(metres_, &QLineEdit::editingFinished, this, [this] {
        bool ok = false;
        const double m = QString(metres_->text()).replace(',', '.').toDouble(&ok);
        PlayerPosition p = map_->position();
        if (!ok || !std::isfinite(m)) return metres_->setText(QString::number(p.metres, 'f', 1));
        if (std::abs(roundedMetres(m) - p.metres) < 1e-9) return;
        p.metres = roundedMetres(m);
        emit edited(p);
    });
}

QStringList PositionBox::words() const { return {tr("Position"), tr("Distance to the dummy (m)")}; }

void PositionBox::setRange(double metres) {
    map_->setRange(metres);
    for (const auto& [m, b] : ranges_) b->setChecked(m == metres);
}

void PositionBox::describe(const PlayerPosition& p, bool set) {
    if (!metres_->hasFocus()) metres_->setText(QString::number(p.metres, 'f', 1));
    if (metres_->property("engine").toBool() == set) {   // the style's "the app's own value" look
        metres_->setProperty("engine", !set);
        metres_->style()->unpolish(metres_);
        metres_->style()->polish(metres_);
    }
    reset_->setVisible(set);
    auto line = [](const QColor& colour, const QString& name, double reach, bool in) {
        return tr("<span style='color:%1'>%2</span> (within %3 m): <b>%4</b>")
            .arg(theme::css(colour), name).arg(reach).arg(in ? tr("yes") : tr("no"));
    };
    state_->setText(line(proximityColour(), tr("In Proximity"), kProximity, p.metres <= kProximity) + "<br>" +
                    line(nearbyColour(), tr("Nearby"), kNearby, p.metres <= kNearby) + "<br>" +
                    tr("<span style='color:%1'>%2</span> (%3 m or more): <b>%4</b>")
                        .arg(theme::css(distantColour()), tr("Distant")).arg(tob::constants::kDistantMetres)
                        .arg(p.metres >= tob::constants::kDistantMetres - 1e-9 ? tr("yes") : tr("no")));
}

void PositionBox::show(const std::optional<PlayerPosition>& set, double assumedMetres, std::optional<bool> matters) {
    PlayerPosition p = set.value_or(PlayerPosition{});
    if (!set) p.metres = assumedMetres;
    map_->setPosition(p, set.has_value());
    if (p.metres > map_->range())   // zoom out far enough to see it
        for (const auto& [m, b] : ranges_)
            if (m >= p.metres) {
                setRange(m);
                break;
            }
    describe(map_->position(), set.has_value());
    QString note = set ? QString() : tr("Not set: the app assumes %1.").arg(metresText(p.metres));
    if (matters && !*matters) note += (note.isEmpty() ? "" : " ") + tr("The distance does not change this build's DPS.");
    note_->setText(note);
    note_->setVisible(!note.isEmpty());
}
