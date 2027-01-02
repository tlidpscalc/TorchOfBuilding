#include "GearView.h"

#include "Lang.h"
#include "Keywords.h"
#include "HoverStyle.h"
#include "PricelessLook.h"
#include "Theme.h"

#include <QApplication>
#include <QDrag>
#include <QDragEnterEvent>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace {

const char* kMime = "application/x-tob-item";

// Card colours by rarity, from the owner's screenshots: crafted gear pink with 6 affixes ("crafted"), purple with 3-5
// ("rare"), teal with 1-2 ("magic"), grey with none ("base"); legendary orange-brown, Vorax gear and Ultimate
// legendaries red.
struct Palette {
    QColor top, bottom, name, cardTop, cardBottom;
};

Palette colours(const QString& rarity) {
    if (rarity == "legendary") return {"#b0702e", "#5a3014", "#f2893b", "#4e3322", "#2b1b10"};
    if (rarity == "vorax" || rarity == "ultimate") return {"#a8302a", "#4e1410", "#ff6a4c", "#4e1c18", "#2a0e0c"};
    if (rarity == "crafted") return {"#b24890", "#521a40", "#f4b6dc", "#4c1e3e", "#26101f"};
    // Crafted gear with fewer affixes (owner's screenshot, 2026-10-31): 1-2 teal, 3-5 purple; 6 is the pink above, none
    // the grey "base" below.
    if (rarity == "magic") return {"#2f8f9c", "#123c44", "#9fe4ee", "#1d3c42", "#0f2024"};
    if (rarity == "rare") return {"#7a55b4", "#33224e", "#cdb6f4", "#33284a", "#1a1426"};
    if (rarity == "base") return {"#6c6c6c", "#2c2c2c", "#e2e2e2", "#363636", "#1c1c1c"};   // uncrafted (New item wizard)
    if (rarity == "epic") return {"#b8961e", "#54420c", "#f6dc6a", "#4a3e14", "#262008"};   // Epic Hero Memories (owner)
    if (rarity == "netherking") return {"#b0388c", "#4e1440", "#f4a6e4", "#4c1c42", "#24101f"};   // owner's slate cards
    return {"#445468", "#1e2834", "#dfe5ec", "#2c3542", "#181e26"};
}

// The tiles and the item cards copy the game's look in every theme (owner, 2026-12-06: the gear hover is the game's
// tooltip, rarity backgrounds and warm text); only their corners follow the App style.
const QColor kText("#ece5dc");
const QColor kDim("#aaa298");

} // namespace

QColor tierColor(int tier) {
    if (tier <= 0) return QColor("#e8473c");
    if (tier == 1) return QColor("#eb963c");
    if (tier <= 4) return QColor("#bb8df7");   // T2-T4 purple, T5-T7 teal (owner's in-game screenshot, 2026-10-31)
    return QColor("#72c4ed");
}

QFrame* cardBox(const ItemCard::Row& row) {
    auto* box = new QFrame;
    box->setObjectName("cardBox");
    const bool framed = row.frame.isValid() && row.frame.alpha() > 0, affix = row.marker.isValid();
    box->setProperty("tempered", framed && affix);
    const QString ground = !framed ? QString("transparent")
                           : affix ? QString("qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 rgba(70, 84, 170, 60), "
                                             "stop:0.5 rgba(70, 84, 170, 15), stop:1 rgba(70, 84, 170, 60))")
                                   : QString("rgba(255, 255, 255, 12)");
    box->setStyleSheet(QString("#cardBox { border: 1px solid %1; border-radius: %3px; background: %2; }")
                           .arg(framed ? row.frame.name() : QString("transparent"), ground).arg(affix ? 0 : theme::radiusSmall()));
    auto* line = new QHBoxLayout(box);
    line->setContentsMargins(6, 3, 6, 3);
    line->setSpacing(8);
    return box;
}

QPixmap blendingPot(bool ultimate, int size) {
    const QColor light = ultimate ? QColor("#e0504a") : QColor("#f5c75a");   // gold; red for an Aromatic Talent
    const QColor dark = ultimate ? QColor("#8c1e1e") : QColor("#a8741e");
    QPixmap pot(size * 2, size * 2);   // drawn at twice the size, then scaled down smoothly
    pot.fill(Qt::transparent);
    QPainter p(&pot);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(size * 2 / 32.0, size * 2 / 32.0);
    p.setPen(Qt::NoPen);
    // A squat round body, a short neck and a wider lip, lit from the top left.
    QRadialGradient body(QPointF(12, 15), 16);
    body.setColorAt(0, light);
    body.setColorAt(1, dark);
    p.setBrush(body);
    p.drawEllipse(QRectF(4, 10, 24, 19));
    p.setBrush(dark);
    p.drawRect(QRectF(11, 7, 10, 5));
    p.setBrush(light);
    p.drawRoundedRect(QRectF(8.5, 4.5, 15, 4), 2, 2);
    p.end();
    return pot.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

QPixmap tierBox(const QString& label, const QColor& color, double scale) {
    QFont font;
    font.setPixelSize(static_cast<int>(std::lround(11 * scale)));
    font.setWeight(QFont::DemiBold);
    // One size for every box, "T0"'s (owner, 2026-10-31); a longer label ("T0+") gets a smaller font to fit, so the
    // column stays even.
    const int w = std::max(QFontMetrics(font).horizontalAdvance("T0"), QFontMetrics(font).horizontalAdvance("T1")) +
                  static_cast<int>(std::lround(8 * scale)),
              h = static_cast<int>(std::lround(15 * scale));
    while (font.pixelSize() > 7 && QFontMetrics(font).horizontalAdvance(label) > w - 4) font.setPixelSize(font.pixelSize() - 1);
    // Drawn at the screen's own scale, so it is shown pixel for pixel (a 2x box shrunk to a 125% or 150% screen blurs).
    const qreal dpr = std::max<qreal>(1.0, qApp ? qApp->devicePixelRatio() : 1.0);
    QPixmap box(static_cast<int>(std::ceil(w * dpr)), static_cast<int>(std::ceil(h * dpr)));
    box.setDevicePixelRatio(dpr);
    box.fill(Qt::transparent);
    QPainter p(&box);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    const qreal pen = std::max<qreal>(1.0, scale);
    p.setPen(QPen(color, pen));
    p.setBrush(QColor(30, 20, 18, 220));
    p.drawRect(QRectF(pen / 2, pen / 2, w - pen, h - pen));
    p.setFont(font);
    p.drawText(QRectF(0, 0, w, h), Qt::AlignCenter, label);
    p.end();
    return box;
}

void stylePrimaryButton(QPushButton* button) {
    QFont f = button->font();
    f.setPointSizeF(f.pointSizeF() * 1.25);
    f.setBold(true);
    button->setFont(f);
    button->setCursor(Qt::PointingHandCursor);
    // The game's gold button in every theme; only its corners follow the App style.
    theme::onChange(button, [button] {
        button->setStyleSheet(QString("QPushButton { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #f0c45a, "
                                      "stop:1 #c8901e); color: #1b1916; border: 1px solid #f6dc8c; border-radius: %1px; "
                                      "padding: 8px 26px; }"
                                      "QPushButton:hover { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #f8d474, "
                                      "stop:1 #d8a02c); }"
                                      "QPushButton:pressed { background: #b88018; }"
                                      "QPushButton:disabled { background: #4a4232; color: #8f8878; border-color: #5c533e; }")
                                  .arg(theme::radiusSmall()));
    });
}

ItemTile::ItemTile(QWidget* parent) : QWidget(parent) {
    setFixedSize(sizeHint());
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
}

void ItemTile::setItem(long long id, const QString& rarity, const QPixmap& picture, const QString& title, bool priceless) {
    id_ = id;
    rarity_ = rarity;
    priceless_ = priceless;
    picture_ = picture;
    title_ = title;
    emptyLabel_.clear();
    update();
}

void ItemTile::setEmpty(const QString& label) {
    id_ = 0;
    rarity_.clear();
    priceless_ = false;
    picture_ = {};
    title_.clear();
    emptyLabel_ = label;
    update();
}

void ItemTile::setCorner(const QString& letter) {
    corner_ = letter;
    update();
}

void ItemTile::setTint(const QColor& accent) {
    tint_ = accent;
    update();
}

void ItemTile::setCaption(const QString& caption, int lines) {
    caption_ = caption;
    captionLines_ = lines;
    update();
}

QRectF ItemTile::captionRect(const QRectF& r, QFont& f) const {
    f.setBold(true);
    const QRect room(0, 0, int(r.width()) - 6, 1000);
    const auto fits = [&] {
        const QRect took = QFontMetrics(f).boundingRect(room, Qt::AlignCenter | Qt::TextWordWrap, caption_);
        return took.width() <= room.width() && took.height() <= captionLines_ * QFontMetrics(f).height() + 1;
    };
    const int height = std::max(this->height() < 100 ? 0 : 18, captionLines_ * QFontMetrics(f).height());   // the same on each tile, whatever its words
    while (f.pointSizeF() > 6.0 && !fits()) f.setPointSizeF(f.pointSizeF() - 0.5);
    return QRectF(r.left(), r.bottom() - height - (captionLines_ > 1 ? 6 : 4), r.width(), height);
}

void ItemTile::setSelected(bool selected) {
    selected_ = selected;
    update();
}

void ItemTile::setPick(bool checkable, bool picked) {
    if (checkable == checkable_ && picked == picked_) return;
    checkable_ = checkable;
    picked_ = picked;
    update();
}

void ItemTile::setDisabledText(const QString& text) {
    disabledText_ = text;
    setToolTip(text);
    update();
}

// The batch selection's mark in the tile's top-right corner: a gold disc with a dark tick when picked, an empty ring
// in select mode (the game's multi-select marks are gold).
void ItemTile::paintPickMark(QPainter& p, const QRectF& r) const {
    const QRectF mark(r.right() - 21, r.top() + 4, 17, 17);
    p.setPen(QPen(QColor(picked_ ? "#5a4210" : "#9aa6b2"), 1.5));
    p.setBrush(picked_ ? QColor("#e8c050") : QColor(0, 0, 0, 150));
    p.drawEllipse(mark);
    if (!picked_) return;
    QPainterPath tick;
    tick.moveTo(mark.left() + 4.2, mark.center().y() + 0.3);
    tick.lineTo(mark.left() + 7.3, mark.bottom() - 4.4);
    tick.lineTo(mark.right() - 3.8, mark.top() + 5.0);
    p.setPen(QPen(QColor("#1d1405"), 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(tick);
}

void ItemTile::paintEvent(QPaintEvent*) {
    if (const auto read = std::exchange(pictureLater_, nullptr)) picture_ = read();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
    QPainterPath shape;
    shape.addRoundedRect(r, theme::radiusSmall(), theme::radiusSmall());

    if (id_ == 0) {
        p.fillPath(shape, QColor("#18212c"));
        p.setPen(QPen(QColor(dropHover_ ? "#e8c050" : hover_ ? "#4d6175" : "#2c3a4a"), dropHover_ ? 2 : 1));
        p.drawPath(shape);
        p.setPen(QColor(disabledText_.isEmpty() ? "#5d6e80" : "#4a5562"));
        QFont f = font();
        f.setPointSizeF(f.pointSizeF() * 0.9);
        p.setFont(f);
        p.drawText(r.adjusted(4, 4, -4, -22), Qt::AlignCenter | Qt::TextWordWrap,
                   disabledText_.isEmpty() ? emptyLabel_ : disabledText_);
    } else {
        const bool priceless = priceless_ && !tint_.isValid();   // a tint says something of its own ("check this")
        Palette c = colours(rarity_);
        if (tint_.isValid()) {
            // The hue of the Hero page's own background (HeroEditor::applyTheme), lit enough to stand out as a card.
            float h, s, v;
            tint_.getHsvF(&h, &s, &v);
            c.top = QColor::fromHsvF(h, 0.6f, 0.5f);
            c.bottom = QColor::fromHsvF(h, 0.6f, 0.2f);
            c.name = QColor::fromHsvF(h, std::min(s, 0.7f), 0.95f);
        }
        if (priceless) {
            priceless::paintTile(p, r, theme::radiusSmall(), rarity_);
        } else {
            QLinearGradient g(r.topLeft(), r.bottomLeft());
            g.setColorAt(0, c.top.darker(150));
            g.setColorAt(0.55, c.top);
            g.setColorAt(1, c.bottom);
            p.fillPath(shape, g);
            // The bright strip along the bottom edge.
            p.fillRect(QRectF(r.left() + 1, r.bottom() - 4, r.width() - 2, 3), c.name);
        }
        if (!picture_.isNull()) {
            QFont f = font();
            const double foot = caption_.isEmpty() ? 22.0 : captionRect(r, f).height() + 4.0;
            const QRectF art = height() >= 100 ? r.adjusted(8, 10, -8, -foot) : r.adjusted(3, 3, -3, caption_.isEmpty() ? -6 : -foot);   // a small one is all picture
            // in the picture's own pixels (a sharp one drawn for a high-DPI screen keeps its sharpness)
            const double dpr = picture_.devicePixelRatio();
            const QPixmap scaled = picture_.scaled((art.size() * dpr).toSize(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
            const QSizeF shown = scaled.deviceIndependentSize();
            p.drawPixmap(QPointF(art.center().x() - shown.width() / 2.0, art.center().y() - shown.height() / 2.0), scaled);
        } else if (caption_ != title_) {
            // No picture (custom items, or the game art not downloaded): the name instead.
            // A word wider than the tile (Russian has them) makes the letters smaller.
            p.setPen(kText);
            const auto room = r.adjusted(6, 6, -6, -22);
            QFont f = font();
            const auto widest = [&] {
                double w = 0.0;
                for (const QString& word : title_.split(QRegularExpression("[ -]"))) w = std::max(w, QFontMetricsF(f).horizontalAdvance(word));
                return w;
            };
            while (f.pointSizeF() > 6.0 && widest() > room.width()) f.setPointSizeF(f.pointSizeF() - 0.5);
            p.setFont(f);
            p.drawText(room, Qt::AlignCenter | Qt::TextWordWrap, title_);
        }
        const bool marked = picked_ || selected_ || hover_;
        p.setPen(QPen(QColor(picked_ ? "#e8c050" : selected_ ? "#f2d070" : hover_ ? "#e6dccb" : "#0e141b"), marked ? 2 : 1.5));
        if (marked || !priceless) p.drawPath(shape);   // a Priceless tile has its own frame
        if (picked_ || checkable_) paintPickMark(p, r);
        if (!caption_.isEmpty()) {
            QFont f = font();
            const QRectF at = captionRect(r, f);
            p.setFont(f);
            p.setPen(QColor("#f2ead8"));
            p.drawText(at.adjusted(3, 0, -3, 0), Qt::AlignCenter | Qt::TextWordWrap, caption_);
            p.setFont(font());
        }
    }
    if (!corner_.isEmpty()) {
        const QRectF badge = caption_.isEmpty() ? QRectF(r.center().x() - 9, r.bottom() - 22, 18, 18)
                                                : QRectF(r.right() - 22, r.top() + 4, 18, 18);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 120));
        p.drawEllipse(badge);
        p.setPen(QColor("#e6e2dc"));
        p.drawText(badge, Qt::AlignCenter, corner_);
    }
}

void ItemTile::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) {
        pressed_ = true;
        pressPos_ = e->pos();
    }
    QWidget::mousePressEvent(e);
}

void ItemTile::mouseMoveEvent(QMouseEvent* e) {
    if (pressed_ && draggable_ && id_ != 0 && (e->pos() - pressPos_).manhattanLength() >= QApplication::startDragDistance()) {
        pressed_ = false;
        emit left();
        if (dragStarter_) {
            dragStarter_(e->globalPosition().toPoint());
            return;
        }
        auto* drag = new QDrag(this);
        auto* mime = new QMimeData;
        mime->setData(kMime, QByteArray::number(id_));
        drag->setMimeData(mime);
        drag->setPixmap(grab().scaled(width() * 3 / 4, height() * 3 / 4, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        drag->setHotSpot(QPoint(width() * 3 / 8, height() * 3 / 8));
        drag->exec(Qt::MoveAction);
        return;
    }
    QWidget::mouseMoveEvent(e);
}

void ItemTile::mouseReleaseEvent(QMouseEvent* e) {
    if (pressed_ && e->button() == Qt::LeftButton && rect().contains(e->pos())) emit clicked();
    pressed_ = false;
    QWidget::mouseReleaseEvent(e);
}

void ItemTile::mouseDoubleClickEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) emit doubleClicked();
    pressed_ = false;
}

void ItemTile::contextMenuEvent(QContextMenuEvent* e) {
    emit left();
    emit menuRequested(e->globalPos());
}

void ItemTile::enterEvent(QEnterEvent*) {
    hover_ = true;
    update();
    emit hovered();
}

void ItemTile::leaveEvent(QEvent*) {
    hover_ = false;
    update();
    emit left();
}

void ItemTile::dragEnterEvent(QDragEnterEvent* e) {
    if (!e->mimeData()->hasFormat(kMime) || !disabledText_.isEmpty()) return;
    dropHover_ = true;
    update();
    e->acceptProposedAction();
}

void ItemTile::dragLeaveEvent(QDragLeaveEvent*) {
    dropHover_ = false;
    update();
}

void ItemTile::dropEvent(QDropEvent* e) {
    dropHover_ = false;
    update();
    const long long id = e->mimeData()->data(kMime).toLongLong();
    if (id <= 0) return;
    e->acceptProposedAction();
    emit dropped(id);
}

namespace {

// The picker's buttons: small and dark like the tab's, the select toggle gold when on, Delete red (it removes items).
// They sit on the Gear and Slate boards, so they keep the boards' colours; corners follow the App style.
QString pickerSheet(const QString& accent) {
    return QString("QPushButton { background: #18212c; color: #d8d2c6; border: 1px solid #3a4a5c; border-radius: %2px;"
                   " padding: 3px 10px; }"
                   "QPushButton:hover { border-color: %1; }"
                   "QPushButton:checked { background: #3a2f14; color: #f2d070; border-color: #e8c050; }"
                   "QPushButton:disabled { color: #5d6e80; border-color: #2c3a4a; }")
        .arg(accent)
        .arg(theme::radiusSmall());
}

QPushButton* pickerButton(const QString& text, QHBoxLayout* row) {
    auto* b = new QPushButton(text);
    b->setCursor(Qt::PointingHandCursor);
    theme::onChange(b, [b] { b->setStyleSheet(pickerSheet("#e8c050")); });
    row->addWidget(b);
    return b;
}

} // namespace

InventoryPicker::InventoryPicker(QWidget* parent) : QWidget(parent) {
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(4);
    mode_ = pickerButton(tr("Select"), row);
    mode_->setCheckable(true);
    mode_->setToolTip(tr("Pick several to delete at once: a click ticks or unticks.\n"
                         "Also without it: Ctrl-click adds or removes one, Shift-click adds a run."));
    all_ = pickerButton(tr("Select all"), row);
    all_->setToolTip(tr("Tick everything the inventory shows (what the search keeps)"));
    clear_ = pickerButton(tr("Clear"), row);
    clear_->setToolTip(tr("Untick everything"));
    delete_ = pickerButton(tr("Delete"), row);
    theme::onChange(delete_, [b = delete_] {
        b->setStyleSheet(pickerSheet(theme::current().error.name()) +
                         "QPushButton:enabled { background: #4a1a1a; color: #f4d2d2; border-color: #a83a3a; }"
                         "QPushButton:enabled:hover { border-color: #ff6a6a; }");
    });
    delete_->setToolTip(tr("Delete the ticked ones (Delete key); Undo brings them back"));
    connect(mode_, &QPushButton::toggled, this, [this](bool on) {
        if (!on) picked_.clear();
        showPicks();
    });
    connect(all_, &QPushButton::clicked, this, &InventoryPicker::selectAll);
    connect(clear_, &QPushButton::clicked, this, &InventoryPicker::clear);
    connect(delete_, &QPushButton::clicked, this, [this] {
        if (!picked_.empty()) emit deleteRequested();
    });
    showPicks();
}

void InventoryPicker::setShown(TileGrid* grid) {
    grid_ = grid;
    shown_.clear();
    for (const ItemTile* tile : grid->tiles()) shown_.push_back(tile->id());
    const std::set<long long> shown(shown_.begin(), shown_.end());
    for (auto it = picked_.begin(); it != picked_.end();) it = shown.count(*it) ? std::next(it) : picked_.erase(it);
    showPicks();
}

bool InventoryPicker::click(long long id, Qt::KeyboardModifiers mods, long long current) {
    const auto at = [this](long long x) { return std::find(shown_.begin(), shown_.end(), x); };
    if (id <= 0 || at(id) == shown_.end()) return false;
    if (mods & Qt::ShiftModifier) {
        const long long from = anchor_ > 0 && at(anchor_) != shown_.end() ? anchor_ : current;
        auto a = at(from), b = at(id);
        if (a == shown_.end()) a = b;
        if (a > b) std::swap(a, b);
        for (auto it = a; it <= b; ++it) picked_.insert(*it);
    } else if (mods & Qt::ControlModifier) {
        // The first Ctrl-click keeps the tile already selected, as a list's does.
        if (picked_.empty() && current > 0 && current != id && at(current) != shown_.end()) picked_.insert(current);
        if (!picked_.erase(id)) picked_.insert(id);
        anchor_ = id;
    } else if (selectMode()) {
        if (!picked_.erase(id)) picked_.insert(id);
        anchor_ = id;
    } else {
        anchor_ = id;
        if (!picked_.empty()) clear();
        return false;
    }
    showPicks();
    return true;
}

std::vector<long long> InventoryPicker::picked() const {
    std::vector<long long> out;
    for (long long id : shown_)
        if (picked_.count(id)) out.push_back(id);
    return out;
}

bool InventoryPicker::selectMode() const { return mode_->isChecked(); }

void InventoryPicker::setSelectMode(bool on) { mode_->setChecked(on); }

void InventoryPicker::selectAll() {
    picked_.insert(shown_.begin(), shown_.end());
    showPicks();
}

void InventoryPicker::clear() {
    picked_.clear();
    anchor_ = 0;
    showPicks();
}

// The ticks on the tiles, and the buttons: Select alone until select mode is on or something is ticked.
void InventoryPicker::showPicks() {
    const bool active = selectMode() || !picked_.empty();
    if (grid_)
        for (ItemTile* tile : grid_->tiles()) tile->setPick(selectMode(), picked_.count(tile->id()) > 0);
    all_->setVisible(active);
    clear_->setVisible(active);
    delete_->setVisible(active);
    all_->setEnabled(picked_.size() < shown_.size());
    clear_->setEnabled(!picked_.empty());
    delete_->setEnabled(!picked_.empty());
    delete_->setText(picked_.empty() ? tr("Delete") : tr("Delete %1...").arg(picked_.size()));
}

bool confirmBatchDelete(QWidget* parent, const QString& title, const QString& question, const QStringList& names,
                        const QString& note) {
    QStringList shown = names.mid(0, 10);
    if (names.size() > 10) shown << InventoryPicker::tr("... and %1 more").arg(names.size() - 10);
    QMessageBox box(QMessageBox::Question, title, question, QMessageBox::Yes | QMessageBox::No, parent);
    box.setInformativeText(shown.join(QChar('\n')) + QString("\n\n") + note);
    box.setDefaultButton(QMessageBox::No);
    box.button(QMessageBox::Yes)->setText(InventoryPicker::tr("Delete"));
    return box.exec() == QMessageBox::Yes;
}

void TileGrid::setDropHandler(std::function<bool(long long)> accepts, std::function<void(long long)> dropped) {
    accepts_ = std::move(accepts);
    dropped_ = std::move(dropped);
    setAcceptDrops(true);
}

void TileGrid::paintEvent(QPaintEvent*) {
    if (!dropHover_) return;
    // A worn item over the inventory: a gold frame where it will land.
    QPainter p(this);
    p.setPen(QPen(QColor("#f2d070"), 2, Qt::DashLine));
    p.drawRect(QRectF(rect()).adjusted(1, 1, -1, -1));
}

void TileGrid::dragEnterEvent(QDragEnterEvent* e) {
    if (!accepts_ || !e->mimeData()->hasFormat(kMime) || !accepts_(e->mimeData()->data(kMime).toLongLong())) return;
    dropHover_ = true;
    update();
    e->acceptProposedAction();
}

void TileGrid::dragLeaveEvent(QDragLeaveEvent*) {
    dropHover_ = false;
    update();
}

void TileGrid::dropEvent(QDropEvent* e) {
    dropHover_ = false;
    update();
    const long long id = e->mimeData()->data(kMime).toLongLong();
    if (id <= 0 || !dropped_) return;
    e->acceptProposedAction();
    dropped_(id);
}

void TileGrid::setTiles(const std::vector<ItemTile*>& tiles) {
    for (ItemTile* t : tiles_) {   // hidden now: deleted later (one may be the tile whose click led here)
        t->hide();
        t->deleteLater();
    }
    tiles_ = tiles;
    for (ItemTile* t : tiles_) {
        t->setParent(this);
        t->setFixedSize(size_);
        t->show();
    }
    place();
    updateGeometry();
}

namespace {
constexpr int kGap = 6;
}

void TileGrid::showOnly(const std::vector<bool>& shown) {
    setUpdatesEnabled(false);
    for (std::size_t i = 0; i < tiles_.size(); ++i) tiles_[i]->setVisible(i < shown.size() && shown[i]);
    place();
    updateGeometry();
    setUpdatesEnabled(true);
}

QSize TileGrid::sizeHint() const { return {4 * (size_.width() + kGap), heightForWidth(4 * (size_.width() + kGap))}; }

int TileGrid::heightForWidth(int w) const {
    const int cols = std::max(1, (w + kGap) / (size_.width() + kGap));
    const int shown = static_cast<int>(std::count_if(tiles_.begin(), tiles_.end(), [](const ItemTile* t) { return !t->isHidden(); }));
    return std::max(size_.height(), (shown + cols - 1) / cols * (size_.height() + kGap));
}

void TileGrid::resizeEvent(QResizeEvent*) { place(); }

void TileGrid::place() {
    const int cols = std::max(1, (width() + kGap) / (size_.width() + kGap));
    int at = 0;
    for (ItemTile* t : tiles_) {
        if (t->isHidden()) continue;
        t->move(at % cols * (size_.width() + kGap), at / cols * (size_.height() + kGap));
        ++at;
    }
    setMinimumHeight(heightForWidth(width()));
}

ItemCardPopup::ItemCardPopup(QWidget* parent) : QFrame(parent, Qt::ToolTip | Qt::FramelessWindowHint) {
    setAttribute(Qt::WA_ShowWithoutActivating);
    roundHoverCard(this);
    keywords::holdable(this);
    setFixedWidth(310);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    if (parent) parent->installEventFilter(this);
}

// A window of its own: it goes with the page or dialog it describes, which may close with the mouse still on the tile (a
// double-click in New item; reported 2026-12-30: the card stayed on the screen until the crafting window closed).
bool ItemCardPopup::eventFilter(QObject* o, QEvent* e) {
    if (e->type() == QEvent::Hide && o == parent()) hide();
    return QFrame::eventFilter(o, e);
}

namespace {

keywords::Label* label(const QString& text, const QColor& color, double scale = 1.0, bool bold = false) {
    auto* l = new keywords::Label(text);
    l->setWordWrap(true);
    l->setTextFormat(Qt::PlainText);
    QFont f = l->font();
    f.setPointSizeF(f.pointSizeF() * scale);
    f.setBold(bold);
    l->setFont(f);
    QPalette pal = l->palette();
    pal.setColor(QPalette::WindowText, color);
    l->setPalette(pal);
    return l;
}

QFrame* rule() {
    auto* line = new QFrame;
    line->setFixedHeight(1);
    line->setStyleSheet("background: rgba(255,255,255,40);");
    return line;
}

// The Energy bar under the Energy number, gold over dark.
class EnergyBar : public QWidget {
public:
    EnergyBar(double share) : share_(share) { setFixedSize(180, 4); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), QColor(0, 0, 0, 120));
        p.fillRect(QRect(0, 0, static_cast<int>(width() * std::clamp(share_, 0.0, 1.0)), height()), QColor("#e8c050"));
    }

private:
    double share_;
};

} // namespace

namespace {

// "Silent Avowal:+(10-15)% Cast Speed(Inactive)": a graft's row, its legendary in front and the mark behind.
QString rowInLanguage(const QString& english) {
    if (const QString whole = lang::line(english); whole != english) return whole;
    static const QString kInactive = "(Inactive)";
    QStringList lines = english.split('\n');
    const bool inactive = lines[0].endsWith(kInactive);
    if (inactive) lines[0].chop(kInactive.size());
    QString from;
    if (const qsizetype colon = lines[0].indexOf(':'); colon > 0)
        if (const QString legendary = lines[0].left(colon), other = lang::name(legendary); other != legendary) {
            from = other + ":";
            lines[0].remove(0, colon + 1);
        }
    lines[0] = from + lang::line(lines[0]) + (inactive ? ItemCardPopup::tr("(Inactive)") : QString());
    for (qsizetype i = 1; i < lines.size(); ++i) lines[i] = lang::line(lines[i]);
    return lines.join('\n');
}

// "INT Helmet(Helmet)": the gear type and the body part.
QString typeInLanguage(const QString& english) {
    const qsizetype open = english.lastIndexOf('(');
    if (open < 0) return lang::name(english);
    const QString type = english.left(open), part = english.mid(open + 1).chopped(1);
    const auto word = [](const QString& w) {
        const QString other = lang::name(w);
        return other != w ? other : ItemCardPopup::tr(w.toUtf8().constData());
    };
    return word(type) + "(" + word(part) + ")";
}

// "Pre-fix (2/3)": the section's name and its count.
QString headingInLanguage(const QString& english) {
    const qsizetype open = english.indexOf(" (");
    return ItemCardPopup::tr(english.left(open).toUtf8().constData()) + (open < 0 ? QString() : english.mid(open));
}

// What the two above look up, listed for the translators.
[[maybe_unused]] constexpr const char* kCardWords[] = {
    QT_TRANSLATE_NOOP("ItemCardPopup", "Base Affix"),      QT_TRANSLATE_NOOP("ItemCardPopup", "Sequence"),
    QT_TRANSLATE_NOOP("ItemCardPopup", "Blending Affix"),  QT_TRANSLATE_NOOP("ItemCardPopup", "Pre-fix"),
    QT_TRANSLATE_NOOP("ItemCardPopup", "Suffix"),          QT_TRANSLATE_NOOP("ItemCardPopup", "Legendary affix"),
    QT_TRANSLATE_NOOP("ItemCardPopup", "Vorax Gear"),      QT_TRANSLATE_NOOP("ItemCardPopup", "Custom affixes"),
    QT_TRANSLATE_NOOP("ItemCardPopup", "Helmet"),          QT_TRANSLATE_NOOP("ItemCardPopup", "Chest"),
    QT_TRANSLATE_NOOP("ItemCardPopup", "Hands"),           QT_TRANSLATE_NOOP("ItemCardPopup", "Feet"),
    QT_TRANSLATE_NOOP("ItemCardPopup", "Waist"),           QT_TRANSLATE_NOOP("ItemCardPopup", "Neck"),
    QT_TRANSLATE_NOOP("ItemCardPopup", "Finger"),          QT_TRANSLATE_NOOP("ItemCardPopup", "One-Handed"),
    QT_TRANSLATE_NOOP("ItemCardPopup", "Two-Handed")};

} // namespace

QLabel* cardBanner(const CardBanner& banner) {
    auto* l = new QLabel(banner.text);
    l->setObjectName("cardBanner");
    l->setTextFormat(Qt::PlainText);
    l->setAlignment(Qt::AlignCenter);
    QColor fill = banner.colour;
    fill.setAlpha(60);
    l->setStyleSheet(QString("color: %1; background: %2; border: 1px solid %3; border-radius: %4px; padding: 3px 8px; font-weight: bold;")
                         .arg(banner.colour.lighter(150).name(), theme::css(fill), banner.colour.name()).arg(theme::radiusSmall()));
    return l;
}

ItemCard inLanguage(ItemCard card) {
    if (lang::english()) return card;
    card.translated = true;
    card.name = lang::name(card.name);
    card.typeLine = typeInLanguage(card.typeLine);
    for (auto& [section, heading] : card.headings) heading = headingInLanguage(heading);
    for (ItemCard::Row& row : card.rows) {
        row.text = row.ritual ? lang::name(rowInLanguage(row.text)) : rowInLanguage(row.text);
        row.detailText = row.ritual ? lang::name(rowInLanguage(row.detailText)) : rowInLanguage(row.detailText);
    }
    return card;
}

void ItemCardPopup::paintEvent(QPaintEvent* e) {
    QFrame::paintEvent(e);
    if (priceless_.isEmpty()) return;
    QPainter p(this);
    const QPointF art = art_ ? QPointF(art_->mapTo(this, art_->rect().center())) : QPointF(width() - 46.0, 44.0);
    priceless::paintCard(p, rect(), theme::radius(), priceless_, art);
}

void ItemCardPopup::showCard(const ItemCard& card, const QRect& tileGlobal) {
    // Rebuilt for each item (the rows differ in number and kind), in a new inner widget so nothing of the last card
    // is left showing.
    delete content_;
    notes_ = nullptr;
    tile_ = tileGlobal;
    content_ = new QWidget;
    content_->setAttribute(Qt::WA_TranslucentBackground);
    layout()->addWidget(content_);
    auto* v = new QVBoxLayout(content_);
    v->setContentsMargins(14, 12, 14, 12);
    v->setSpacing(6);
    const Palette c = colours(card.rarity);
    priceless_ = card.priceless ? card.rarity : QString();
    const QColor ink = kText, dim = card.priceless ? QColor("#bdb8b2") : kDim;   // lighter over the coloured top
    const auto word = [&card](const char* english) { return card.translated ? tr(english) : QString(english); };
    setStyleSheet(QString("ItemCardPopup { border-radius: %4px; border: 1px solid %1; background: qlineargradient(x1:0, y1:0, "
                          "x2:0, y2:1, stop:0 %2, stop:1 %3); }")
                      .arg(c.top.name(), c.cardTop.name(), c.cardBottom.name())
                      .arg(theme::radius()));
    if (card.priceless) setStyleSheet("ItemCardPopup { border: 1px solid transparent; background: transparent; }");   // paintEvent draws it

    if (!card.banner.text.isEmpty()) v->addWidget(cardBanner(card.banner));
    auto* head = new QHBoxLayout;
    auto* titles = new QVBoxLayout;
    titles->setSpacing(2);
    // The game writes it so, with no space before the dash: "Sky Severing Sword- Priceless".
    keywords::Label* title = card.priceless ? label(card.name + word(QT_TR_NOOP("- Priceless")), priceless::nameColour(card.rarity), 1.35, true)
                                            : label(card.name, c.name, 1.35, true);
    title->setName();
    titles->addWidget(title);
    if (!card.typeLine.isEmpty()) {
        keywords::Label* type = label(card.typeLine, dim);
        type->setName();   // the base's name on a legendary
        titles->addWidget(type);
    }
    if (card.requiredLevel > 0) titles->addWidget(label(word(QT_TR_NOOP("Require lv %1")).arg(card.requiredLevel), dim));
    if (card.energy > 0) {
        titles->addWidget(label(word(QT_TR_NOOP("Energy %1")).arg(card.energy), ink));
        titles->addWidget(new EnergyBar(card.energyMax > 0 ? double(card.energy) / card.energyMax : 1.0));
    }
    head->addLayout(titles, 1);
    art_ = nullptr;
    if (!card.picture.isNull()) {
        auto* art = new QLabel;
        art->setPixmap(card.picture.scaled(QSize(64, 64) * card.picture.devicePixelRatio(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        art->setAlignment(Qt::AlignTop | Qt::AlignRight);
        head->addWidget(art, 0, Qt::AlignTop);
        art_ = art;
    }
    v->addLayout(head);
    if (!card.rows.empty() || card.corroded || !card.notes.isEmpty() || card.banner.text.isEmpty()) v->addWidget(rule());
    if (card.corroded) {
        QLabel* corroded = label(word(QT_TR_NOOP("Corroded")), QColor("#a678f0"));
        QFont f = corroded->font();
        f.setUnderline(true);
        corroded->setFont(f);
        v->addWidget(corroded);
        v->addWidget(rule());
    }
    for (std::size_t i = 0; i < card.rows.size(); ++i) {
        const ItemCard::Row& row = card.rows[i];
        const bool newSection = i > 0 && row.section != card.rows[i - 1].section;
        const auto heading = card.headings.find(row.section);
        if ((details_ || card.bands) && heading != card.headings.end() && (i == 0 || newSection)) {
            // The game's grey band over each section: "Pre-fix (3/3)".
            QLabel* band = label(heading->second, dim, 1.05);
            band->setContentsMargins(8, 3, 8, 3);
            band->setAutoFillBackground(true);
            QPalette pal = band->palette();
            pal.setColor(QPalette::Window, QColor(255, 255, 255, 28));
            band->setPalette(pal);
            v->addWidget(band);
        } else if (newSection) {
            v->addWidget(rule());
        }
        const QColor text = row.textColor.isValid() ? row.textColor : ink;
        const QString shown = details_ && !row.detailText.isEmpty() ? row.detailText : row.text;
        if (!row.marker.isValid() && !row.ritual) {
            keywords::Label* plain = label(shown, text);
            if (row.frame.isValid()) {
                QFrame* box = cardBox(row);
                if (row.section == 0) plain->setAlignment(Qt::AlignCenter);
                box->layout()->addWidget(plain);
                v->addWidget(box);
            } else {
                v->addWidget(plain);
            }
            continue;
        }
        QFrame* box = row.frame.isValid() ? cardBox(row) : nullptr;
        auto* line = box ? static_cast<QHBoxLayout*>(box->layout()) : new QHBoxLayout;
        line->setSpacing(8);
        // A Blending Ritual has the game's pot and its name as a link; other lines a diamond or a ring.
        QLabel* mark = label(row.circle ? QString::fromUtf8("○") : row.brand ? QString::fromUtf8("◈") : row.hollow ? QString::fromUtf8("◇") : QString::fromUtf8("◆"), row.marker);
        if (row.ritual) {
            mark->setWordWrap(false);   // a word-wrapped label sizes to its (empty) text and hides the picture
            // The diamonds' size and column: as wide as a diamond, as tall as a line of text, centred in it.
            mark->setPixmap(blendingPot(row.ultimate, 13));
            mark->setFixedSize(details_ ? 26 : 12, mark->fontMetrics().height());
            mark->setAlignment(Qt::AlignCenter);
        } else if (details_ && !row.tierLabel.isEmpty()) {
            mark->setWordWrap(false);
            mark->setPixmap(tierBox(row.tierLabel, row.marker));
            mark->setFixedSize(26, std::max(mark->fontMetrics().height(), 16));   // the whole box, however small the font
            mark->setAlignment(Qt::AlignCenter);
        } else if (details_) {
            mark->setFixedWidth(26);
            mark->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
        } else {
            mark->setFixedWidth(12);
            mark->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
        }
        line->addWidget(mark, 0, Qt::AlignTop);
        keywords::Label* body = label(shown, row.ritual ? QColor("#4fc8e0") : text);
        if (row.ritual) {
            // A core talent's name, or a plain ritual's own line.
            if (const keywords::Word* talent = keywords::core(shown)) body->setWhole(talent);
        }
        line->addWidget(body, 1);
        if (box) v->addWidget(box);
        else v->addLayout(line);
    }
    if (!card.wornIn.isEmpty()) {
        v->addWidget(rule());
        auto* foot = new QHBoxLayout;
        foot->addWidget(label(card.wornIn, dim));
        foot->addStretch();
        foot->addWidget(label(word(QT_TR_NOOP("Equipped")), dim));
        foot->addStretch();
        v->addLayout(foot);
    }
    if (!card.notes.isEmpty()) {
        v->addWidget(rule());
        notes_ = new QLabel(card.notes.join("<br>"));
        notes_->setWordWrap(true);
        notes_->setTextFormat(Qt::RichText);
        notes_->setStyleSheet("color: #d8d2c8;");
        v->addWidget(notes_);
    }

    placeBeside();
    show();
    raise();
}

void ItemCardPopup::setNotes(const QStringList& notes) {
    if (!notes_ || !isVisible()) return;
    notes_->setText(notes.join("<br>"));
    placeBeside();   // the text may take a line more
}

// Beside the tile, on whichever side has room.
void ItemCardPopup::placeBeside() {
    fitHoverCard(this);
    const QRect& tileGlobal = tile_;
    const QRect screen = (QGuiApplication::screenAt(tileGlobal.center()) ? QGuiApplication::screenAt(tileGlobal.center())
                                                                         : QGuiApplication::primaryScreen())
                             ->availableGeometry();
    QPoint at(tileGlobal.right() + 8, tileGlobal.top());
    if (at.x() + width() > screen.right()) at.setX(tileGlobal.left() - 8 - width());
    at.setY(std::clamp(at.y(), screen.top(), std::max(screen.top(), screen.bottom() - height())));
    move(keywords::place(this, at, size()));
}
