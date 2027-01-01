#include "HoverChip.h"

#include "Theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>

#include <algorithm>

HoverChip::HoverChip(const QPixmap& picture, int size, const QString& text, const QString& badge) {
    setObjectName("summaryHover");
    setAttribute(Qt::WA_Hover);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(2, 2, 2, 2);
    row->setSpacing(6);
    auto* icon = new QLabel;
    icon->setFixedSize(size, size);
    icon->setAlignment(Qt::AlignCenter);
    if (!picture.isNull()) {
        const qreal dpr = devicePixelRatioF();
        QPixmap scaled = picture.scaled(QSize(size, size) * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        scaled.setDevicePixelRatio(dpr);
        icon->setPixmap(scaled);
    } else {
        QString initials;
        static const QRegularExpression tag("<[^>]*>|&\\w+;");
        for (const QString& word : QString(text).replace(tag, " ").split(' ', Qt::SkipEmptyParts))
            if (initials.size() < 2 && word[0].isLetter()) initials += word[0].toUpper();
        icon->setText(initials);
        icon->setStyleSheet(QString("background: %1; color: %2; border-radius: %3px; font-weight: bold;")
                                .arg(theme::css(theme::current().alternate), theme::css(theme::current().text))
                                .arg(theme::radiusSmall()));
    }
    if (!badge.isEmpty()) {
        auto* mark = new QLabel(badge, icon);
        // A dark badge on the picture in every theme (it sits on the game's art).
        mark->setStyleSheet(QString("background: rgba(20, 20, 24, 210); color: #f0e0a0; border-radius: %2px; padding: 0 2px; font-size: %1px;")
                                .arg(std::max(9, size / 3)).arg(std::min(3, theme::radiusSmall())));
        mark->adjustSize();
        mark->move(size - mark->width(), size - mark->height());
    }
    row->addWidget(icon);
    if (!text.isEmpty()) {
        auto* label = new QLabel(text);
        label->setTextFormat(Qt::RichText);
        label->setTextInteractionFlags(Qt::NoTextInteraction);
        label->setWordWrap(text.size() > 16);   // "Lv. 40" stays on one line
        if (label->wordWrap()) label->setMinimumWidth(60);
        row->addWidget(label, 1);
    }
}

void HoverChip::enterEvent(QEnterEvent*) {
    if (show) show(this);
}
void HoverChip::leaveEvent(QEvent*) {
    if (hide) hide();
}
void HoverChip::hideEvent(QHideEvent*) {
    if (hide && underMouse()) hide();
}

QPixmap roundIcon(const QPixmap& picture, int size, const QColor& fill, const QColor& ring, qreal dpr, double inset) {
    QPixmap out(QSize(size, size) * dpr);
    out.setDevicePixelRatio(dpr);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRectF r(1, 1, size - 2, size - 2);
    p.setPen(QPen(ring, 1.5));
    p.setBrush(fill);
    p.drawEllipse(r);
    if (!picture.isNull()) {
        QPainterPath clip;
        clip.addEllipse(r.adjusted(1, 1, -1, -1));
        p.setClipPath(clip);
        const QRectF in = r.adjusted(size * inset, size * inset, -size * inset, -size * inset);
        const QSizeF fit = QSizeF(picture.size()).scaled(in.size(), Qt::KeepAspectRatio);
        p.drawPixmap(QRectF(in.center() - QPointF(fit.width() / 2, fit.height() / 2), fit), picture, QRectF(picture.rect()));
    }
    return out;
}

QPixmap emptySlot(int size, qreal dpr, bool plus) {
    QPixmap out(QSize(size, size) * dpr);
    out.setDevicePixelRatio(dpr);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r(1.5, 1.5, size - 3, size - 3);
    const theme::Tokens& t = theme::current();
    auto alpha = [](QColor c, int a) {
        c.setAlpha(a);
        return c;
    };
    p.setPen(QPen(alpha(t.muted, 170), 1.5, plus ? Qt::SolidLine : Qt::DashLine));
    p.setBrush(alpha(t.base, 200));
    p.drawEllipse(r);
    if (!plus) return out;
    p.setPen(QPen(alpha(t.text, 210), std::max(1.5, size / 14.0), Qt::SolidLine, Qt::RoundCap));
    const double arm = size * 0.2;
    p.drawLine(r.center() - QPointF(arm, 0), r.center() + QPointF(arm, 0));
    p.drawLine(r.center() - QPointF(0, arm), r.center() + QPointF(0, arm));
    return out;
}

LinkedRow::LinkedRow() {
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);
}

void LinkedRow::add(QWidget* w) { static_cast<QHBoxLayout*>(layout())->addWidget(w, 0, Qt::AlignVCenter); }

void LinkedRow::finish() { static_cast<QHBoxLayout*>(layout())->addStretch(1); }

void LinkedRow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QColor line = theme::current().muted;
    line.setAlpha(150);
    p.setPen(QPen(line, 2));
    QWidget* last = nullptr;
    for (QWidget* w : findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
        if (last) p.drawLine(QPointF(last->geometry().center()), QPointF(w->geometry().center()));
        last = w;
    }
}
