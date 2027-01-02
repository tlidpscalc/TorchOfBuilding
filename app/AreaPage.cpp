#include "AreaPage.h"

#include "Lang.h"
#include "Theme.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QScrollBar>
#include <QTransform>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>

namespace {

constexpr int kMostPixels = 460;   // the diagram's side
constexpr double kRanges[] = {2, 3, 4, 6, 8, 10, 12, 15, 20, 25, 30, 40, 60, 100, 200, 500};

using Kind = tob::AreaCircle::Kind;

QString metres(double m) { return AreaPage::tr("%1 m").arg(QString::number(std::round(m * 100.0) / 100.0)); }

QString nameOf(const tob::AreaMap::Circle& c) {
    const QString skill = lang::skill(QString::fromStdString(c.skill));
    if (c.circle.ownSkill || c.circle.name.empty()) return skill;
    const QString part = c.circle.name == "Massive Fang"           ? AreaPage::tr("Massive Fang")
                         : c.circle.name == "Shadow Tracking Area" ? AreaPage::tr("Shadow Tracking Area")
                         : c.circle.name == "Terra"                ? AreaPage::tr("Terra")
                         : c.circle.name == "Fire Bomb"            ? AreaPage::tr("Fire Bomb")
                         : c.circle.name == "Terra at its widest"  ? AreaPage::tr("Terra at its widest")
                         : c.circle.name == "Storm at its widest"  ? AreaPage::tr("Storm at its widest")
                         : c.circle.name == "Fissure"              ? AreaPage::tr("Fissure")
                         : c.circle.name == "Fissure at its widest" ? AreaPage::tr("Fissure at its widest")
                         : c.circle.name == "Pummel"               ? AreaPage::tr("Pummel")
                         : c.circle.name == "Electric Field"       ? AreaPage::tr("Electric Field")
                         : c.circle.name == "First wave"           ? AreaPage::tr("First wave")
                         : c.circle.name == "Waves with a Demolisher Charge" ? AreaPage::tr("Waves with a Demolisher Charge")
                         : c.circle.name == "Ember explosion"      ? AreaPage::tr("Ember explosion")
                         : c.circle.name == "Sweep Slash"          ? AreaPage::tr("Sweep Slash")
                         : c.circle.name == "Steep Strike"         ? AreaPage::tr("Steep Strike")
                                                                   : QString::fromStdString(c.circle.name);
    return AreaPage::tr("%1: %2").arg(skill, part);
}

QString namesOf(const std::vector<std::string>& skills) {
    QStringList out;
    for (const std::string& s : skills) out << lang::skill(QString::fromStdString(s));
    return out.join(", ");
}

// "5.5 m reach, 90° wide".
QString sizeOf(const tob::AreaCircle& c) {
    if (c.fan > 0.0) return AreaPage::tr("%1 reach, %2° wide").arg(metres(c.radius)).arg(c.fan);
    if (c.width > 0.0) return AreaPage::tr("%1 long, %2 wide").arg(metres(c.radius), metres(c.width));
    return AreaPage::tr("%1 radius").arg(metres(c.radius));
}

QPen penOf(const tob::AreaMap::Circle& c, const QColor& colour, double width) {
    QPen pen(colour, width);
    if (c.circle.kind == Kind::Reach) pen.setDashPattern({5.0, 3.0});
    return pen;
}

QColor hitColour(bool hits) {
    const theme::Tokens& t = theme::current();
    return theme::readable(hits ? t.gain : t.loss, t.base);
}

// The legend under a part's map: green for those that hit the dummy, red for those that miss it.
class HitKey : public QWidget {
public:
    HitKey(bool hits, double count) : hits_(hits) {
        setObjectName("areaHitKey");
        auto* h = new QHBoxLayout(this);
        h->setContentsMargins(18, 0, 0, 0);
        auto* words = new QLabel((hits ? AreaPage::tr("%1 hit the dummy") : AreaPage::tr("%1 miss")).arg(std::round(count * 100.0) / 100.0));
        words->setObjectName("areaHits");
        h->addWidget(words);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QColor fill = hitColour(hits_);
        p.setPen(QPen(fill, 1.5));
        fill.setAlpha(90);
        p.setBrush(fill);
        p.drawEllipse(QPointF(7, height() / 2.0), 5, 5);
    }

private:
    bool hits_;
};

// How far from you a part reaches, every copy of it drawn.
double reachOf(const tob::AreaCircle& c) {
    double most = c.radius + c.ahead;
    for (const auto& copy : c.copies)
        if (copy.width <= 0.0) most = std::max(most, std::max(std::abs(copy.ahead), std::abs(copy.side)) + (copy.radius > 0.0 ? copy.radius : c.radius));
    return most;
}

// A circle's line in its row, drawn as on the diagram.
class Swatch : public QWidget {
public:
    Swatch(const tob::AreaMap::Circle& c, int index) : circle_(c), index_(index) { setFixedSize(26, 18); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(penOf(circle_, AreaDiagram::colour(index_), 2.5));
        p.drawLine(QPointF(2, height() / 2.0), QPointF(width() - 2, height() / 2.0));
    }

private:
    tob::AreaMap::Circle circle_;
    int index_;
};

QLabel* wrapped(const char* name) {
    auto* l = new QLabel;
    l->setObjectName(name);
    l->setWordWrap(true);
    l->setTextFormat(Qt::PlainText);
    return l;
}

} // namespace

// --- AreaDiagram -------------------------------------------------------------------------------------------------

AreaDiagram::AreaDiagram(QWidget* parent) : QWidget(parent) {
    setObjectName("areaDiagram");
    setMinimumWidth(180);
    setFixedHeight(kMostPixels + rangemap::kRuler);
    setAccessibleName(tr("Skill areas"));
    theme::onChange(this, [this] { update(); });
}

void AreaDiagram::setCircles(std::vector<tob::AreaMap::Circle> circles, double enemyMetres) {
    circles_ = std::move(circles);
    enemyMetres_ = enemyMetres;
    update();
}

void AreaDiagram::setPart(const tob::AreaMap::Circle& part, int colourIndex, double metresShown, double enemyMetres) {
    firstColour_ = colourIndex;
    metresShown_ = metresShown;
    setCircles({part}, enemyMetres);
}

QColor AreaDiagram::colour(int index) {
    static const QColor kColours[] = {{74, 158, 255}, {255, 150, 50},  {90, 200, 110}, {230, 100, 190},
                                      {235, 205, 70}, {70, 205, 215}, {240, 95, 85},  {165, 125, 245}};
    return theme::readable(kColours[index % std::size(kColours)], theme::current().base);
}

rangemap::Scale AreaDiagram::scale() const {
    const double side = std::min(width(), height() - rangemap::kRuler);
    double most = std::max(metresShown_, enemyMetres_ + rangemap::kDummyMetres);
    for (const auto& c : circles_) most = std::max(most, c.circle.radius + c.circle.ahead);
    most *= 1.05;   // room for the line
    const auto range = std::ranges::find_if(kRanges, [most](double r) { return r >= most; });
    return {QRectF((width() - side) / 2.0, 0, side, side).adjusted(1, 1, -1, -1), range != std::end(kRanges) ? *range : most, font()};
}

QPainterPath AreaDiagram::outline(const tob::AreaCircle& c) const {
    const rangemap::Scale s = scale();
    const double ppm = s.pixelsPerMetre(), r = c.radius * ppm;
    const QPointF at = s.square.center() + QPointF(c.ahead * ppm, 0.0);
    QPainterPath path;
    if (c.width > 0.0) path.addRect(QRectF(at - QPointF(0.0, c.width * ppm / 2.0), QSizeF(r, c.width * ppm)));
    else if (c.fan <= 0.0) path.addEllipse(at, r, r);
    else {
        path.moveTo(at);
        path.arcTo(QRectF(at - QPointF(r, r), QSizeF(2.0 * r, 2.0 * r)), -c.fan / 2.0, c.fan);
        path.closeSubpath();
    }
    return path;
}

QPainterPath AreaDiagram::outline(const tob::AreaCircle& c, const tob::AreaCircle::Copy& copy) const {
    const rangemap::Scale s = scale();
    const double ppm = s.pixelsPerMetre();
    const double r = (copy.radius > 0.0 ? copy.radius : c.radius) * ppm;
    QPainterPath path;
    if (copy.width <= 0.0) path.addEllipse(s.square.center() + QPointF(copy.ahead, -copy.side) * ppm, r, r);
    else path.addRect(QRectF(0.0, -copy.width * ppm / 2.0, c.radius * ppm, copy.width * ppm));
    if (copy.width <= 0.0) return path;
    QTransform turn;
    turn.translate(s.square.center().x(), s.square.center().y());
    turn.rotate(-copy.angle);
    return turn.map(path);
}

// Each copy of a part where it lands, the misses below.
void AreaDiagram::drawCopies(QPainter& p, const tob::AreaCircle& c) const {
    for (const bool hits : {false, true})
        for (const auto& copy : c.copies) {
            if (copy.hits != hits) continue;
            QColor fill = hitColour(hits);
            p.setPen(QPen(fill, 2.0));
            fill.setAlpha(45);
            p.setBrush(fill);
            p.drawPath(outline(c, copy));
        }
}

void AreaDiagram::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const rangemap::Scale s = scale();
    rangemap::panel(p, s);
    p.save();
    p.setClipRect(s.square);
    rangemap::circles(p, s);
    rangemap::dummy(p, s.square.center() + QPointF(enemyMetres_ * s.pixelsPerMetre(), 0.0), s.pixelsPerMetre());
    if (metresShown_ > 0.0 && circles_.size() == 1 && !circles_[0].circle.copies.empty()) drawCopies(p, circles_[0].circle);
    else drawCircles(p);
    rangemap::player(p, s.square.center(), 0.0, theme::current().gold);
    if (metresShown_ <= 0.0) drawRadii(p);   // a part's own map has its size written below it
    p.restore();
    rangemap::ruler(p, s);
}

// The biggest first, each lightly filled, so a small one stays visible inside. Circles of the same size: the one below
// gets a wider line, which shows on both sides of the one above.
void AreaDiagram::drawCircles(QPainter& p) const {
    const rangemap::Scale s = scale();
    for (std::size_t i = 0; i < circles_.size(); ++i) {
        const double r = circles_[i].circle.radius * s.pixelsPerMetre();
        int above = 0;
        for (std::size_t k = i + 1; k < circles_.size(); ++k)
            if (r - circles_[k].circle.radius * s.pixelsPerMetre() < 2.0) ++above;
        const QColor line = colour(firstColour_ + static_cast<int>(i));
        QColor fill = line;
        fill.setAlpha(circles_[i].circle.kind == Kind::Reach ? 0 : 30);
        p.setPen(penOf(circles_[i], line, 2.0 + 4.0 * above));
        p.setBrush(fill);
        p.drawPath(outline(circles_[i].circle));
    }
}

void AreaDiagram::drawRadii(QPainter& p) const {
    const theme::Tokens& t = theme::current();
    const rangemap::Scale s = scale();
    const QPointF c = s.square.center();
    const QRectF inside = s.square.adjusted(3, 3, -3, -3);
    QFont bold = s.small();
    bold.setBold(true);
    p.setFont(bold);
    std::vector<QRectF> taken{QRectF(c - QPointF(9, 9), QSizeF(24, 18))};   // you; then the dummy
    const double dummy = std::max(17.0, rangemap::kDummyMetres * s.pixelsPerMetre());
    taken.push_back(QRectF(c + QPointF(enemyMetres_ * s.pixelsPerMetre() - dummy, -dummy), QSizeF(2.0 * dummy, 2.0 * dummy)));
    for (std::size_t i = 0; i < circles_.size(); ++i) {
        const double r = circles_[i].circle.radius * s.pixelsPerMetre();
        const QString text = metres(circles_[i].circle.radius);
        const QSizeF size = QFontMetricsF(bold).size(0, text) + QSizeF(8, 2);
        QRectF best;
        double least = 1e18;
        for (int k = 0; k < 24 && least > 0.0; ++k) {   // round the circle from the lower right, each start further on
            const double fan = circles_[i].circle.fan;   // a fan's: along its own arc
            const double a = (fan > 0.0 ? fan * (std::fmod(0.15 + k / 24.0, 1.0) - 0.5) : -40.0 + 75.0 * static_cast<double>(i) + 15.0 * k) *
                             std::numbers::pi / 180.0;
            QRectF box(QPointF(0, 0), size);
            box.moveCenter(c + QPointF(circles_[i].circle.ahead * s.pixelsPerMetre(), 0.0) + (circles_[i].circle.width > 0.0 ? QPointF(r * (1.0 - k / 30.0), 0.0) : QPointF(std::cos(a), -std::sin(a)) * r));
            box.moveLeft(std::clamp(box.left(), inside.left(), inside.right() - box.width()));
            box.moveTop(std::clamp(box.top(), inside.top(), inside.bottom() - box.height()));
            double covered = 0.0;
            for (const QRectF& o : taken) {
                const QRectF both = o.intersected(box);
                if (!both.isEmpty()) covered += both.width() * both.height();
            }
            if (covered < least) {
                least = covered;
                best = box;
            }
        }
        taken.push_back(best);
        QColor back = t.window;
        back.setAlpha(225);
        p.setPen(QPen(colour(firstColour_ + static_cast<int>(i)), 1));
        p.setBrush(back);
        p.drawRoundedRect(best, theme::radiusSmall(), theme::radiusSmall());
        p.setPen(t.textStrong);
        p.drawText(best, Qt::AlignCenter, text);
    }
}

// --- AreaPage ----------------------------------------------------------------------------------------------------

AreaPage::AreaPage(QWidget* parent) : QScrollArea(parent) {
    setObjectName("areaPage");
    setWidgetResizable(true);
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* page = new QWidget;
    page->setObjectName("areaBody");
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(8, 8, 8, 8);
    v->setSpacing(8);
    message_ = wrapped("areaMessage");
    v->addWidget(message_);
    diagram_ = new AreaDiagram;
    v->addWidget(diagram_);
    parts_ = new QWidget;
    partsLayout_ = new QGridLayout(parts_);
    partsLayout_->setContentsMargins(0, 0, 0, 0);
    partsLayout_->setSpacing(6);
    v->addWidget(parts_);
    rows_ = new QWidget;
    rowsLayout_ = new QVBoxLayout(rows_);
    rowsLayout_->setContentsMargins(0, 0, 0, 0);
    rowsLayout_->setSpacing(4);
    v->addWidget(rows_);
    unknown_ = wrapped("areaUnknown");
    v->addWidget(unknown_);
    hint_ = wrapped("areaHint");
    v->addWidget(hint_);
    v->addStretch(1);
    setWidget(page);
    restyle();
    theme::onChange(this, [this] { restyle(); });
    setMap({}, false);
}

// The diagram is as tall as it is wide. Its side comes from the page's outer width, always with room for the scroll bar:
// taken from its own width, the bar it brings up would narrow it, hide again, and so on without end.
void AreaPage::resizeEvent(QResizeEvent* event) {
    const QMargins m = widget()->layout()->contentsMargins();
    const int side = width() - verticalScrollBar()->sizeHint().width() - m.left() - m.right();
    diagram_->setFixedHeight(std::clamp(side, diagram_->minimumWidth(), kMostPixels) + rangemap::kRuler);
    placeParts();
    QScrollArea::resizeEvent(event);
}

void AreaPage::fillParts() {
    while (QLayoutItem* item = partsLayout_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    auto ofSkill = [this](const std::string& skill) {
        std::vector<int> out;
        for (std::size_t i = 0; i < map_.circles.size(); ++i)
            if (map_.circles[i].skill == skill && !map_.circles[i].circle.ownSkill) out.push_back(static_cast<int>(i));
        return out;
    };
    std::vector<std::string> done;
    for (const tob::AreaMap::Circle& first : map_.circles) {
        if (std::ranges::find(done, first.skill) != done.end()) continue;
        done.push_back(first.skill);
        const std::vector<int> parts = ofSkill(first.skill);
        if (parts.size() < 2) continue;
        double most = 0.0;
        for (const int i : parts) most = std::max(most, reachOf(map_.circles[i].circle));
        for (const int i : parts) {
            auto* frame = new QFrame;
            frame->setObjectName("areaPart");
            auto* v = new QVBoxLayout(frame);
            v->setContentsMargins(6, 5, 6, 5);
            v->setSpacing(3);
            auto* name = wrapped("areaPartName");
            name->setText(nameOf(map_.circles[i]));
            v->addWidget(name);
            auto* map = new AreaDiagram;
            map->setObjectName("areaPartDiagram");
            map->setMinimumWidth(140);
            map->setPart(map_.circles[i], i, most, map_.enemyMetres);
            v->addWidget(map);
            auto* size = wrapped("areaPartSize");
            size->setText(sizeOf(map_.circles[i].circle));
            v->addWidget(size);
            if (const tob::AreaCircle& c = map_.circles[i].circle; c.thrown > 0.0) {
                if (c.hitting > 0.0) v->addWidget(new HitKey(true, c.hitting));
                if (c.thrown - c.hitting > 1e-9) v->addWidget(new HitKey(false, c.thrown - c.hitting));
            }
            v->addStretch(1);
            partsLayout_->addWidget(frame, partsLayout_->count(), 0);
        }
    }
    parts_->setVisible(partsLayout_->count() > 0);
    placeParts();
}

void AreaPage::placeParts() {
    const QMargins m = widget()->layout()->contentsMargins();
    const int room = width() - verticalScrollBar()->sizeHint().width() - m.left() - m.right(), gap = partsLayout_->spacing();
    const int columns = room >= 2 * 170 + gap ? 2 : 1, side = (room - gap * (columns - 1)) / columns - 14;
    std::vector<QWidget*> frames;
    while (QLayoutItem* item = partsLayout_->takeAt(0)) {
        frames.push_back(item->widget());
        delete item;
    }
    for (std::size_t i = 0; i < frames.size(); ++i) {
        frames[i]->findChild<AreaDiagram*>()->setFixedHeight(std::clamp(side, 140, 300) + rangemap::kRuler);
        partsLayout_->addWidget(frames[i], static_cast<int>(i) / columns, static_cast<int>(i) % columns);
    }
    partsLayout_->setColumnStretch(0, 1);
    partsLayout_->setColumnStretch(1, columns == 2 ? 1 : 0);
}

void AreaPage::restyle() {
    const theme::Tokens& t = theme::current();
    setStyleSheet(QString("#areaPage, #areaBody { background: transparent; }"
                          "#areaRow, #areaPart { background: %1; border: 1px solid %2; border-radius: %3px; }"
                          "#areaRow QLabel { background: transparent; }"
                          "#areaPart QLabel { background: transparent; }"
                          "#areaName, #areaPartName { color: %4; } #areaRadius, #areaPartSize { color: %5; font-weight: 600; } #areaHits { color: %4; }"
                          "#areaBase, #areaHint { color: %6; } #areaMessage, #areaUnknown { color: %4; }")
                      .arg(theme::css(t.panel), theme::css(t.border))
                      .arg(theme::radiusSmall())
                      .arg(theme::css(t.text), theme::css(t.textStrong), theme::css(t.muted)));
}

void AreaPage::fillRows() {
    while (QLayoutItem* item = rowsLayout_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    int index = 0;
    for (const tob::AreaMap::Circle& c : map_.circles) {
        auto* row = new QFrame;
        row->setObjectName("areaRow");
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(8, 5, 8, 5);
        h->setSpacing(8);
        h->addWidget(new Swatch(c, index++), 0, Qt::AlignVCenter);
        auto* words = new QVBoxLayout;
        words->setSpacing(0);
        auto* name = wrapped("areaName");
        name->setText(nameOf(c));
        words->addWidget(name);
        auto* base = wrapped("areaBase");
        const double times = c.circle.base > 0.0 ? c.circle.radius / c.circle.base : 1.0;
        base->setText(tr("Base %1 x %2").arg(metres(c.circle.base)).arg(times, 0, 'f', 2));
        words->addWidget(base);
        h->addLayout(words, 1);
        auto* radius = new QLabel(metres(c.circle.radius));
        radius->setObjectName("areaRadius");
        h->addWidget(radius, 0, Qt::AlignVCenter);
        rowsLayout_->addWidget(row);
    }
}

void AreaPage::setMap(const tob::AreaMap& map, bool anySkill) {
    map_ = map;
    const bool drawn = !map_.circles.empty();
    diagram_->setCircles(map_.circles, map_.enemyMetres);
    diagram_->setVisible(drawn);
    fillParts();
    fillRows();
    rows_->setVisible(drawn);
    message_->setVisible(!drawn);
    message_->setText(!anySkill              ? tr("Choose a main skill on the Skills tab to see its area here.")
                      : map_.unknown.empty() ? tr("None of your Full DPS skills has an area.")
                                             : tr("Nothing to draw: the radius of your Full DPS skills is not known."));
    QStringList unknown;
    if (!map_.unknown.empty()) unknown << namesOf(map_.unknown);
    for (const tob::AreaMap::Circle& c : map_.unknownParts) unknown << nameOf(c);
    unknown_->setVisible(!unknown.isEmpty());
    unknown_->setText(tr("Radius not known: %1").arg(unknown.join(", ")));
    const bool reach = std::ranges::any_of(map_.circles, [](const auto& c) { return c.circle.kind == Kind::Reach; });
    QStringList hints;
    if (drawn) hints << tr("The gold dot is you and the dummy stands at the Config tab's distance. All areas are drawn around you so you can compare them. In game, some land on the enemy.");
    if (reach) hints << tr("Dashed: how far around you the skill looks for enemies, not the area it hits.");
    hint_->setText(hints.join("\n"));
    hint_->setVisible(!hints.isEmpty());
}
