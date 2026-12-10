#include "CraftBoard.h"
#include "GearView.h"
#include "Theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>

namespace {

constexpr int kStrip = 52;   // the slot's colour strip, with the tier box in it
constexpr int kRing = 34;    // the selection ring's column on the right

QFont scaled(QFont f, double by) {
    f.setPointSizeF(f.pointSizeF() * by);
    return f;
}

// A row's box: the App style's corners (Theme.h).
QPainterPath rowBox(const QRectF& r) {
    QPainterPath path;
    path.addRoundedRect(r, theme::radiusSmall(), theme::radiusSmall());
    return path;
}

} // namespace

// --- BoardSlot -------------------------------------------------------------------------------------

BoardSlot::BoardSlot(QWidget* parent) : QWidget(parent) {
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

QFont BoardSlot::textFont() const { return scaled(font(), 1.2); }

void BoardSlot::setContent(const QString& text, const QString& tier, const QColor& colour, const QPixmap& icon, bool empty,
                           const QColor& textColour) {
    text_ = text;
    tier_ = tier;
    colour_ = colour;
    icon_ = icon;
    empty_ = empty;
    textColour_ = textColour;
    updateGeometry();
    update();
}

void BoardSlot::setSelected(bool selected) {
    selected_ = selected;
    update();
}

void BoardSlot::setDps(const ModDpsValue& value) {
    if (value.hidden) return clearDps();
    dps_ = value;
    setToolTip(value.tip(true));
    if (!hasDps_) updateGeometry();
    hasDps_ = true;
    update();
}

void BoardSlot::clearDps() {
    dps_ = {};
    setToolTip({});
    if (hasDps_) updateGeometry();
    hasDps_ = false;
    update();
}

int BoardSlot::heightForWidth(int width) const {
    const QFontMetrics metrics(textFont());
    const QRect text = metrics.boundingRect(QRect(0, 0, std::max(80, width - kStrip - kRing - 12 - (hasDps_ ? kModDpsWidth : 0)), 10000), Qt::TextWordWrap, text_);
    return std::max(46, text.height() + 18);
}

void BoardSlot::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const theme::Tokens& t = theme::current();
    const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
    p.save();
    p.setClipPath(rowBox(r));
    p.fillRect(r, t.base);
    // The strip: the tier's colour fading to the right, as the game's.
    if (!empty_ && colour_.isValid()) {
        QLinearGradient g(r.topLeft(), QPointF(r.left() + r.width() * 0.45, r.top()));
        QColor strong = colour_;
        strong.setAlpha(150);
        QColor faint = colour_;
        faint.setAlpha(0);
        g.setColorAt(0, strong);
        g.setColorAt(1, faint);
        p.fillRect(r, g);
        p.fillRect(QRectF(r.left(), r.top(), 3, r.height()), colour_);
    }
    p.restore();
    const QRectF strip(r.left(), r.top(), kStrip, r.height());
    if (!icon_.isNull()) {
        const QPixmap pic = icon_.scaled(22, 22, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        p.drawPixmap(QPointF(strip.center().x() - pic.width() / 2.0, strip.center().y() - pic.height() / 2.0), pic);
    } else if (!tier_.isEmpty()) {
        const QPixmap box = tierBox(tier_, colour_, 1.2);
        const QSizeF size = box.deviceIndependentSize();
        p.drawPixmap(QPointF(strip.center().x() - size.width() / 2.0, strip.center().y() - size.height() / 2.0), box);
    } else if (empty_) {
        p.setPen(t.border);
        p.setBrush(t.alternate);
        p.drawRect(QRectF(strip.center().x() - 13, strip.center().y() - 8, 26, 16));
    }
    p.setFont(textFont());
    p.setPen(empty_ ? t.muted : textColour_.isValid() ? theme::readable(textColour_, t.base) : t.text);
    p.drawText(QRectF(r.left() + kStrip + 4, r.top(), r.width() - kStrip - kRing - 8 - (hasDps_ ? kModDpsWidth : 0), r.height()),
               Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap, text_);
    if (hasDps_) {
        p.setFont(scaled(font(), 1.05));
        paintModDps(p, QRectF(r.right() - kRing - kModDpsWidth, r.top(), kModDpsWidth - 4, r.height()), dps_, t.base);
    }
    // The ring on the right; a blue check when selected.
    const QRectF ring(r.right() - kRing + 6, r.center().y() - 11, 22, 22);
    if (selected_) {
        p.setPen(QPen(t.highlight.lighter(140), 2));
        p.setBrush(t.highlight);
        p.drawEllipse(ring);
        p.setPen(QPen(t.highlightText, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath tick;
        tick.moveTo(ring.left() + 6, ring.center().y());
        tick.lineTo(ring.left() + 10, ring.bottom() - 6);
        tick.lineTo(ring.right() - 5, ring.top() + 6);
        p.setBrush(Qt::NoBrush);
        p.drawPath(tick);
    } else {
        p.setPen(QPen(t.border, 1));
        p.setBrush(t.alternate);
        p.drawEllipse(ring);
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(selected_ ? t.textStrong : hover_ ? t.borderStrong : t.border, selected_ ? 2 : 1));
    p.drawPath(rowBox(r));
}

void BoardSlot::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) emit clicked();
}

void BoardSlot::enterEvent(QEnterEvent*) {
    hover_ = true;
    update();
}

void BoardSlot::leaveEvent(QEvent*) {
    hover_ = false;
    update();
}

// --- PickRow ---------------------------------------------------------------------------------------

PickRow::PickRow(QWidget* parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

QFont PickRow::textFont() const { return scaled(font(), 1.12); }

QString PickRow::shown() const { return why_.isEmpty() ? text_ : text_ + "\n(" + why_ + ")"; }

void PickRow::setContent(const QString& text, const QString& tier, const QColor& colour, bool enabled, const QString& why) {
    text_ = text;
    tier_ = tier;
    colour_ = colour;
    enabled_ = enabled;
    why_ = why;
    setCursor(enabled ? Qt::PointingHandCursor : Qt::ArrowCursor);
    setToolTip(why);
    updateGeometry();
    update();
}

void PickRow::setSelected(bool selected) {
    selected_ = selected;
    update();
}

void PickRow::setDps(const ModDpsValue& value) {
    dps_ = value;
    setToolTip(value.tip(false));
    if (!hasDps_) updateGeometry();
    hasDps_ = true;
    update();
}

int PickRow::heightForWidth(int width) const {
    const QFontMetrics metrics(textFont());
    const QRect text = metrics.boundingRect(QRect(0, 0, std::max(80, width - 20 - 56 - (hasDps_ ? kModDpsWidth : 0)), 10000), Qt::TextWordWrap, shown());
    return std::max(40, text.height() + 16);
}

void PickRow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const theme::Tokens& t = theme::current();
    const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
    QLinearGradient g(r.topLeft(), r.bottomLeft());
    const QColor ground = enabled_ ? (hover_ ? t.barHover : t.alternate) : t.window;
    g.setColorAt(0, ground.lighter(108));
    g.setColorAt(1, ground);
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    p.drawPath(rowBox(r));
    p.setFont(textFont());
    p.setPen(enabled_ ? t.textStrong : t.muted);
    p.drawText(QRectF(r.left() + 12, r.top(), r.width() - 12 - 56 - (hasDps_ ? kModDpsWidth : 0), r.height()), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap,
               shown());
    if (hasDps_) {
        p.setFont(scaled(font(), 1.05));
        paintModDps(p, QRectF(r.right() - 56 - kModDpsWidth, r.top(), kModDpsWidth - 4, r.height()), dps_, ground);
    }
    if (!tier_.isEmpty()) {
        QPixmap box = tierBox(tier_, enabled_ ? colour_ : colour_.darker(200), 1.2);
        const QSizeF size = box.deviceIndependentSize();
        p.drawPixmap(QPointF(r.right() - 16 - size.width(), r.center().y() - size.height() / 2.0), box);
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(selected_ ? t.textStrong : t.border, selected_ ? 2 : 1));
    p.drawPath(rowBox(r));
}

void PickRow::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton && enabled_) emit clicked();
}

void PickRow::enterEvent(QEnterEvent*) {
    hover_ = true;
    update();
}

void PickRow::leaveEvent(QEvent*) {
    hover_ = false;
    update();
}

// --- TierBar ---------------------------------------------------------------------------------------

TierBar::TierBar(QWidget* parent) : QWidget(parent) {
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* label = new QLabel("Tier:");
    label->setFont(scaled(label->font(), 1.12));
    layout->addWidget(label);
    boxes_ = new QHBoxLayout;
    boxes_->setSpacing(4);
    layout->addLayout(boxes_);
    layout->addStretch();
}

void TierBar::setTiers(const std::vector<std::string>& tiers, const std::string& chosen) {
    chosen_ = chosen;
    while (QLayoutItem* item = boxes_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    for (const std::string& tier : tiers) {
        const int rank = tier == "0+" ? -1 : std::atoi(tier.c_str());
        auto* button = new QToolButton;
        button->setAutoRaise(true);
        button->setCheckable(true);
        button->setChecked(tier == chosen);
        const QPixmap box = tierBox("T" + QString::fromStdString(tier), tierColor(rank), 1.35);   // drawn at its size: sharp
        button->setIcon(QIcon(box));
        button->setIconSize(box.deviceIndependentSize().toSize());
        button->setToolTip("T" + QString::fromStdString(tier));
        button->setStyleSheet(QString("QToolButton { background: transparent; border: 1px solid transparent; padding: 2px; "
                                      "border-radius: %1px; }"
                                      "QToolButton:checked { border: 2px solid %2; background: %3; }")
                                  .arg(theme::radiusSmall())
                                  .arg(theme::current().textStrong.name(), theme::css(theme::current().text, 30)));
        connect(button, &QToolButton::clicked, this, [this, tier] {
            chosen_ = tier;
            emit tierChosen(tier);
        });
        boxes_->addWidget(button);
    }
}
