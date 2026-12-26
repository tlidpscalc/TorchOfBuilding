#include "VoidChartWindow.h"

#include "EngineWords.h"
#include "GameImages.h"
#include "Keywords.h"
#include "Lang.h"
#include "NetherrealmPanel.h"
#include "Theme.h"
#include "Wording.h"

#include "tob/Netherrealm.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kMargin = 14;
constexpr const char* kSuffix = " Talent Constellation";

}  // namespace

QString constellationName(const std::string& name) {
    const QString english = QString::fromStdString(name);
    if (lang::english()) return english;
    // The Russian and Chinese names say "Talent Constellation" too: most as "...: Vorax", all of the Chinese at the end.
    QString other = lang::name(english + kSuffix);
    if (const qsizetype colon = other.indexOf(": "); colon >= 0) other = other.mid(colon + 2);
    return other.remove(QString::fromUtf8("\xE5\xA4\xA9\xE8\xB5\x8B\xE6\x98\x9F\xE7\xBE\xA4"));
}

VoidChartBoard::VoidChartBoard(const tob::VoidChart& chart, QWidget* parent) : QWidget(parent), chart_(chart) {
    setObjectName("voidChartBoard");
    setMouseTracking(true);
    theme::onChange(this, [this] { update(); });
}

VoidChartBoard::~VoidChartBoard() { delete card_; }

void VoidChartBoard::show(int constellation, const tob::VoidChart::Nodes& active) {
    if (constellation != constellation_) hovered_ = 0;
    constellation_ = constellation;
    active_ = active;
    way_.clear();
    update();
}

QTransform VoidChartBoard::fit() const {
    QRectF box;
    for (int id : chart_.constellations()[constellation_].nodes) {
        const auto& n = *chart_.node(id);
        box = box.united(QRectF(n.x - n.size / 2.0, n.y - n.size / 2.0, n.size, n.size));
    }
    const QRectF room = QRectF(rect()).adjusted(kMargin, kMargin, -kMargin, -kMargin);
    const double scale = std::min({room.width() / box.width(), room.height() / box.height(), 1.0});
    QTransform t;
    t.translate(room.center().x(), room.center().y());
    t.scale(scale, scale);
    t.translate(-box.center().x(), -box.center().y());
    return t;
}

QPoint VoidChartBoard::centreOf(int id) const {
    const auto* n = chart_.node(id);
    return n ? fit().map(QPointF(n->x, n->y)).toPoint() : QPoint();
}

int VoidChartBoard::nodeAt(const QPointF& at) const {
    const QPointF p = fit().inverted().map(at);
    for (int id : chart_.constellations()[constellation_].nodes) {
        const auto& n = *chart_.node(id);
        if (std::hypot(p.x() - n.x, p.y() - n.y) <= n.size / 2.0) return id;
    }
    return 0;
}

// Round, as in game; one that is not active is grey and dim.
const QPixmap& VoidChartBoard::picture(const tob::VoidChart::Node& node, int size, bool bright) {
    QPixmap& kept = pictures_[{node.image + (bright ? "+" : "-"), size}];
    if (!kept.isNull()) return kept;
    const qreal dpr = devicePixelRatioF();
    kept = QPixmap(QSize(size, size) * dpr);
    kept.setDevicePixelRatio(dpr);
    kept.fill(Qt::transparent);
    QPainter p(&kept);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    QPainterPath round;
    round.addEllipse(QRectF(0, 0, size, size));
    p.setClipPath(round);
    p.fillRect(QRectF(0, 0, size, size), QColor("#3a3a3e"));
    QPixmap art = mapItemImage(node.image);
    if (!bright && !art.isNull()) {
        QImage grey = art.toImage().convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < grey.height(); ++y) {
            auto* line = reinterpret_cast<QRgb*>(grey.scanLine(y));
            for (int x = 0; x < grey.width(); ++x) {
                const int g = qGray(line[x]);
                line[x] = qRgba(g, g, g, qAlpha(line[x]) * 55 / 100);
            }
        }
        art = QPixmap::fromImage(grey);
    }
    if (!art.isNull()) p.drawPixmap(QRectF(0, 0, size, size), art, QRectF(art.rect()));
    return kept;
}

void VoidChartBoard::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    p.setPen(QPen(theme::current().border, 1));
    p.setBrush(QColor("#1d1d20"));   // the game's board is dark on every theme
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), theme::radius(), theme::radius());
    const auto& c = chart_.constellations()[constellation_];
    const QTransform t = fit();
    const double scale = t.m11();
    const QColor gold("#e2c07a"), plain("#5c5c62"), way("#8fb7e8");
    auto lit = [&](int id) { return id == c.start || active_.contains(id); };
    for (int id : c.nodes)
        for (int to : chart_.node(id)->links) {
            if (to < id) continue;
            const auto &a = *chart_.node(id), &b = *chart_.node(to);
            const bool on = lit(id) && lit(to), onWay = (way_.contains(id) || lit(id)) && (way_.contains(to) || lit(to));
            p.setPen(QPen(on && !(way_.contains(id) || way_.contains(to)) ? gold : onWay ? way : plain, std::max(1.5, (on || onWay ? 11 : 9) * scale), Qt::SolidLine, Qt::RoundCap));
            p.drawLine(t.map(QPointF(a.x, a.y)), t.map(QPointF(b.x, b.y)));
        }
    for (int id : c.nodes) {
        const auto& n = *chart_.node(id);
        const int size = std::max(8, qRound(n.size * scale));
        const QPointF at = t.map(QPointF(n.x, n.y));
        const QRectF where(at.x() - size / 2.0, at.y() - size / 2.0, size, size);
        p.drawPixmap(where.topLeft(), picture(n, size, lit(id)));
        const QColor ring = way_.contains(id) ? way : lit(id) ? gold : plain;
        p.setPen(QPen(ring, id == hovered_ ? 3.0 : lit(id) || way_.contains(id) ? 2.0 : 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(where);
    }
}

void VoidChartBoard::mouseMoveEvent(QMouseEvent* event) {
    const int at = nodeAt(event->position());
    const int start = chart_.constellations()[constellation_].start;
    if (at != hovered_) {
        hovered_ = at;
        way_.clear();
        if (at && at != start) {
            if (active_.contains(at)) {
                const auto kept = chart_.without(active_, at);
                for (int id : active_)
                    if (!kept.contains(id)) way_.insert(id);
            } else {
                for (int id : chart_.pathTo(active_, at)) way_.insert(id);
            }
        }
        setCursor(at && at != start ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
        if (at && at != start) showCard(at, mapToGlobal(event->position().toPoint()));
        else if (card_ && !keywords::held(card_)) card_->hide();
    }
}

void VoidChartBoard::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    if (const int at = nodeAt(event->position()); at && at != chart_.constellations()[constellation_].start) emit clicked(at);
}

void VoidChartBoard::leaveEvent(QEvent*) {
    hovered_ = 0;
    way_.clear();
    if (card_ && !keywords::held(card_)) card_->hide();
    update();
}

void VoidChartBoard::hideEvent(QHideEvent*) {
    if (card_) card_->hide();
}

void VoidChartBoard::showCard(int id, const QPoint& global) {
    const auto& n = *chart_.node(id);
    if (!card_) {
        card_ = new QFrame(nullptr, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
        card_->setObjectName("voidChartCard");
        card_->setAttribute(Qt::WA_ShowWithoutActivating);
        keywords::holdable(card_);
        cardLines_ = new QVBoxLayout(card_);
        cardLines_->setContentsMargins(12, 10, 12, 10);
        cardLines_->setSpacing(5);
    }
    while (QLayoutItem* old = cardLines_->takeAt(0)) {
        delete old->widget();
        delete old;
    }
    const theme::Tokens& t = theme::current();
    card_->setStyleSheet(theme::cardFrame("#voidChartCard"));
    auto add = [&](const QString& text, const QColor& colour, bool bold, bool name) {
        auto* label = new keywords::Label(text);
        if (name) label->setName();
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        label->setFixedWidth(330);
        label->setStyleSheet("color: " + theme::css(colour) + "; background: transparent;" + (bold ? " font-weight: bold;" : ""));
        cardLines_->addWidget(label);
    };
    add(lang::name(QString::fromStdString(n.kind)), t.cardHeading, true, true);
    for (const std::string& line : n.lines) {
        add(wording::capital(lang::line(QString::fromStdString(line))), t.cardText, false, false);
        const tob::MapLine read = tob::readMapLine(line);
        if (read.mobs) add(tr("Counts in the table by monster"), panelGain(), false, true);
        else if (read.kind == tob::MapLine::Kind::Counted) add(tr("Counts on every map"), panelGain(), false, true);
        else if (read.kind == tob::MapLine::Kind::NotCounted) add(tr("Not counted: %1").arg(enginewords::shown(QString::fromStdString(read.note))), t.cardMuted, false, true);
    }
    for (const std::string& line : n.own) {
        add(wording::capital(lang::line(QString::fromStdString(line))), t.cardText, false, false);
        if (tob::readMapLine(line).mobs) add(tr("Counts in the table by monster"), panelGain(), false, true);
    }
    const int steps = static_cast<int>(way_.size());
    if (steps > 1) add(active_.contains(id) ? tr("A click takes off %1 nodes").arg(steps) : tr("A click activates %1 nodes").arg(steps), t.cardMuted, false, true);
    card_->adjustSize();
    QPoint at = global + QPoint(18, 14);
    if (const QScreen* s = screen()) {
        const QRect room = s->availableGeometry();
        if (at.x() + card_->width() > room.right()) at.setX(global.x() - 14 - card_->width());
        at.setY(std::max(room.top(), std::min(at.y(), room.bottom() - card_->height())));
    }
    card_->move(keywords::place(card_, at, card_->size()));
    card_->show();
}

VoidChartWindow::VoidChartWindow(const tob::VoidChart& chart, QWidget* parent) : QDialog(parent), chart_(chart) {
    setObjectName("voidChartWindow");
    setWindowTitle(tr("Void Chart"));
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    auto* columns = new QHBoxLayout(this);
    auto* left = new QVBoxLayout;
    list_ = new QListWidget;
    list_->setObjectName("voidChartList");
    list_->setFixedWidth(230);
    list_->setIconSize({26, 26});
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    for (const auto& c : chart_.constellations()) {
        const auto* start = chart_.node(c.start);
        const std::string& image = start->image;
        list_->addItem(new QListWidgetItem(QIcon(mapItemImage(image)), {}));
    }
    left->addWidget(list_, 1);
    columns->addLayout(left);
    auto* right = new QVBoxLayout;
    spent_ = new QLabel;
    spent_->setObjectName("voidChartSpent");
    spent_->setTextFormat(Qt::RichText);
    right->addWidget(spent_);
    board_ = new VoidChartBoard(chart_);
    right->addWidget(board_, 1);
    auto* foot = new QHBoxLayout;
    hint_ = new QLabel;
    hint_->setObjectName("voidChartHint");
    hint_->setWordWrap(true);
    foot->addWidget(hint_, 1);
    clearOne_ = new QPushButton(tr("Clear constellation"));
    clearAll_ = new QPushButton(tr("Clear chart"));
    clearAll_->setObjectName("voidChartClear");
    for (QPushButton* b : {clearOne_, clearAll_}) {
        b->setAutoDefault(false);
        foot->addWidget(b);
    }
    right->addLayout(foot);
    columns->addLayout(right, 1);
    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0) board_->show(row, active_);
        refresh();
    });
    connect(board_, &VoidChartBoard::clicked, this, &VoidChartWindow::click);
    connect(clearOne_, &QPushButton::clicked, this, [this] {
        for (int id : chart_.constellations()[std::max(0, list_->currentRow())].nodes) active_.erase(id);
        active_ = chart_.without(active_, 0);   // the freeing node may have gone
        refresh();
        emit changed();
    });
    connect(clearAll_, &QPushButton::clicked, this, [this] {
        active_.clear();
        refresh();
        emit changed();
    });
    theme::onChange(this, [this] { restyle(); });
    list_->setCurrentRow(0);
    restyle();
    resize(940, 720);
}

void VoidChartWindow::restyle() {
    hint_->setStyleSheet("color: " + theme::css(theme::current().muted) + ";");
    refresh();
}

void VoidChartWindow::setActive(const tob::VoidChart::Nodes& active, bool fromLog) {
    active_ = active;
    fromLog_ = fromLog;
    // Opened on a constellation with something in it.
    if (!isVisible() && list_->currentRow() <= 0)
        for (std::size_t c = 0; c < chart_.constellations().size(); ++c)
            if (std::ranges::any_of(chart_.constellations()[c].nodes, [&](int id) { return active_.contains(id); })) {
                list_->setCurrentRow(static_cast<int>(c));
                break;
            }
    refresh();
}

void VoidChartWindow::showConstellation(int index) { list_->setCurrentRow(index); }

void VoidChartWindow::click(int id) {
    if (active_.contains(id)) active_ = chart_.without(active_, id);
    else
        for (int n : chart_.pathTo(active_, id)) active_.insert(n);
    refresh();
    emit changed();
}

QString VoidChartWindow::spent() const {
    const auto cost = chart_.cost(active_);
    return QString("%1/%2 %3/%4").arg(cost.star).arg(chart_.starTalents()).arg(cost.prime).arg(chart_.primeStarTalents());
}

void VoidChartWindow::refresh() {
    const theme::Tokens& t = theme::current();
    const auto cost = chart_.cost(active_);
    auto part = [&](const QString& name, int used, int all) {
        return name.toHtmlEscaped() + " <b style='color:" + (used > all ? t.loss : t.textStrong).name() + "'>" + QString("%1 / %2").arg(used).arg(all) + "</b>";
    };
    spent_->setText(part(tr("Star Talents:"), cost.star, chart_.starTalents()) + "&nbsp;&nbsp;&nbsp;&nbsp;" + part(tr("Prime Star Talents:"), cost.prime, chart_.primeStarTalents()));
    spent_->setToolTip(cost.star > chart_.starTalents() || cost.prime > chart_.primeStarTalents() ? tr("More than a character can have") : QString());
    for (int c = 0; c < list_->count(); ++c) {
        const auto& of = chart_.constellations()[c];
        const auto used = std::ranges::count_if(of.nodes, [&](int id) { return active_.contains(id); });
        const QString name = constellationName(of.name);
        list_->item(c)->setText(used ? name + QString("  %1/%2").arg(used).arg(of.nodes.size() - 1) : name);
        QFont f = list_->font();
        f.setBold(used > 0);
        list_->item(c)->setFont(f);
    }
    const int row = std::max(0, list_->currentRow());
    clearOne_->setEnabled(std::ranges::any_of(chart_.constellations()[row].nodes, [&](int id) { return active_.contains(id); }));
    clearAll_->setEnabled(!active_.empty());
    hint_->setText(fromLog_ && cost.star < chart_.starTalents()
                       ? tr("The game's log does not name every node of a map, only 30 at random each time you log in. If some are missing here, log in again or click them.")
                       : tr("Click a node to activate it with the ones leading to it, click it again to take it off"));
    board_->show(row, active_);
}
