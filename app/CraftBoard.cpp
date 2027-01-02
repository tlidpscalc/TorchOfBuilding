#include "CraftBoard.h"
#include "GearView.h"
#include "Theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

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

// The keyword under the pointer on a row, whose text is painted.
void pointAt(QWidget* row, const keywords::Text& words, const QPointF& at) {
    QRect where;
    const keywords::Word* word = words.at(at, &where);
    keywords::point(row, word, QRect(row->mapToGlobal(where.topLeft()), where.size()));
}

} // namespace

// --- BoardSlot -------------------------------------------------------------------------------------

BoardSlot::BoardSlot(QWidget* parent) : QWidget(parent) {
    setCursor(Qt::PointingHandCursor);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

QFont BoardSlot::textFont() const { return scaled(font(), 1.2); }

void BoardSlot::setContent(const QString& text, const QString& tier, const QColor& colour, const QPixmap& icon, bool empty,
                           const QColor& textColour) {
    text_ = shown_ = text;
    tier_ = tier;
    colour_ = colour;
    icon_ = icon;
    empty_ = empty;
    textColour_ = textColour;
    updateGeometry();
    update();
}

void BoardSlot::setShown(const QString& text) {
    shown_ = text;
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
    const QRect text = metrics.boundingRect(QRect(0, 0, std::max(80, width - kStrip - kRing - 12 - (hasDps_ ? kModDpsWidth : 0)), 10000), Qt::TextWordWrap, shown_);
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
    const QRectF words(r.left() + kStrip + 4, r.top(), r.width() - kStrip - kRing - 8 - (hasDps_ ? kModDpsWidth : 0), r.height());
    words_.set(shown_, textFont(), words.width(), p.pen().color());
    words_.draw(p, words, Qt::AlignVCenter);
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
    p.setPen(QPen(hasFocus() ? t.highlight : selected_ ? t.textStrong : hover_ ? t.borderStrong : t.border, selected_ || hasFocus() ? 2 : 1));
    p.drawPath(rowBox(r));
}

void BoardSlot::mouseMoveEvent(QMouseEvent* e) { pointAt(this, words_, e->position()); }

void BoardSlot::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) emit clicked();
}

void BoardSlot::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Space || e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) emit clicked();
    else QWidget::keyPressEvent(e);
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
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

QFont PickRow::textFont() const { return scaled(font(), 1.12); }

QString PickRow::shown() const { return why_.isEmpty() ? shown_ : shown_ + "\n(" + why_ + ")"; }

void PickRow::setContent(const QString& text, const QString& tier, const QColor& colour, bool enabled, const QString& why) {
    text_ = shown_ = text;
    tier_ = tier;
    colour_ = colour;
    enabled_ = enabled;
    why_ = why;
    setCursor(enabled ? Qt::PointingHandCursor : Qt::ArrowCursor);
    setToolTip(why);
    updateGeometry();
    update();
}

void PickRow::setShown(const QString& text, const QString& why) {
    shown_ = text;
    why_ = why;
    setToolTip(why);
    updateGeometry();
    update();
}

void PickRow::setIcon(const QPixmap& icon) {
    icon_ = icon;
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
    const QRect text = metrics.boundingRect(QRect(0, 0, std::max(80, width - textLeft() - 8 - tierWidth() - (hasDps_ ? kModDpsWidth : 0)), 10000), Qt::TextWordWrap, shown());
    return std::max(icon_.isNull() ? 40 : 48, text.height() + 16);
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
    if (!icon_.isNull()) {
        const QPixmap pic = icon_.scaled(QSize(36, 36) * devicePixelRatioF(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
        const QSizeF size = QSizeF(pic.size()) / devicePixelRatioF();
        p.drawPixmap(QRectF(r.left() + 27 - size.width() / 2, r.center().y() - size.height() / 2, size.width(), size.height()), pic, QRectF(pic.rect()));
    }
    const QRectF words(r.left() + textLeft(), r.top(), r.width() - textLeft() - tierWidth() - (hasDps_ ? kModDpsWidth : 0), r.height());
    words_.set(shown(), textFont(), words.width(), p.pen().color());
    words_.draw(p, words, Qt::AlignVCenter);
    if (hasDps_) {
        p.setFont(scaled(font(), 1.05));
        paintModDps(p, QRectF(r.right() - tierWidth() - kModDpsWidth, r.top(), kModDpsWidth - 4, r.height()), dps_, ground);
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

void PickRow::mouseMoveEvent(QMouseEvent* e) { pointAt(this, words_, e->position()); }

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

// --- PickList --------------------------------------------------------------------------------------

PickList::PickList(QListWidget* options, QWidget* parent) : QWidget(parent), options_(options) {
    options_->setParent(this);
    options_->hide();
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    search_ = new QLineEdit;
    search_->setPlaceholderText(tr("Search affixes"));
    search_->setClearButtonEnabled(true);
    search_->setVisible(options_->count() > 10);
    column->addWidget(search_);
    auto* area = new QScrollArea;
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setMinimumHeight(220);
    auto* holder = new QWidget;
    auto* list = new QVBoxLayout(holder);
    list->setSpacing(8);
    list->setContentsMargins(0, 0, 6, 0);
    for (int i = 0; i < options_->count(); ++i) {
        auto* row = new PickRow;
        connect(row, &PickRow::clicked, options_, [this, i] { options_->setCurrentRow(i); });
        list->addWidget(row);
        rows_.push_back(row);
    }
    list->addStretch();
    area->setWidget(holder);
    column->addWidget(area, 1);
    connect(search_, &QLineEdit::textChanged, this, &PickList::search);
    connect(options_, &QListWidget::currentRowChanged, this, &PickList::refresh);
    refresh();
}

void PickList::refresh() {
    for (int i = 0; i < options_->count(); ++i) {
        const QListWidgetItem* item = options_->item(i);
        rows_[i]->setContent(item->text().replace(" | ", "\n"), "T1", tierColor(1), item->flags() & Qt::ItemIsEnabled, item->toolTip());
        rows_[i]->setSelected(i == options_->currentRow());
    }
}

// By the line as shown, or in English (the option's data).
void PickList::search(const QString& text) {
    if (search_->text() != text) {
        search_->setText(text);
        return;
    }
    const QStringList words = text.split(' ', Qt::SkipEmptyParts);
    for (int i = 0; i < options_->count(); ++i) {
        const QString own = options_->item(i)->text() + " " + options_->item(i)->data(Qt::UserRole).toString();
        rows_[i]->setVisible(std::all_of(words.begin(), words.end(), [&](const QString& w) { return own.contains(w, Qt::CaseInsensitive); }));
    }
}

// --- TierBar ---------------------------------------------------------------------------------------

TierBar::TierBar(QWidget* parent) : QWidget(parent) {
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* label = new QLabel(tr("Tier:"));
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
