#include "SummaryPage.h"

#include "HoverChip.h"

#include "ConfigPage.h"
#include "DpsAsk.h"
#include "Editors.h"
#include "FollowerEditor.h"
#include "GameImages.h"
#include "GearView.h"
#include "HeroEditor.h"
#include "Lang.h"
#include "PactEditor.h"
#include "SkillBoard.h"
#include "SkillCard.h"
#include "SlateEditor.h"
#include "TalentEditor.h"
#include "Theme.h"

#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QGridLayout>
#include <QCheckBox>
#include <QContextMenuEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QPainter>
#include <QPainterPath>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <iterator>
#include <map>

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

QRect globalRect(const QWidget* w) { return {w->mapToGlobal(QPoint(0, 0)), w->size()}; }

// The theme's grey for notes and captions, for style sheets and rich text.
QString grey() { return theme::css(theme::current().muted); }

// A section's title bar: a click folds the section away or back (its tab's link, the arrow after the title, opens the
// tab instead).
class SectionHeader : public QWidget {
public:
    std::function<void()> clicked;

protected:
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton && clicked) clicked();
        e->accept();
    }
};

// A small gold-edged box on a title bar (open the tab, hide the section); a click runs `clicked`, not the bar's fold.
// Its mark is drawn, centred in the box (owner, 2026-12-06: the font's arrow sat off centre).
class BarBox : public QLabel {
public:
    enum class Mark { Arrow, Close };
    BarBox(Mark mark, int size) : mark_(mark) {
        setAlignment(Qt::AlignCenter);
        setFixedSize(size, size);
        setCursor(Qt::PointingHandCursor);
        const theme::Tokens& t = theme::current();
        setStyleSheet(QString("QLabel { color: %2; background: %3; border: 1px solid %4; border-radius: %1px; font-weight: bold; }"
                              " QLabel:hover { background: %5; color: %6; }")
                          .arg(theme::radiusSmall() == 0 ? 0 : std::max(2, size / 6))
                          .arg(theme::css(t.heading), theme::css(t.heading, 28), theme::css(t.heading, 200), theme::css(t.heading, 90),
                               theme::css(t.textStrong)));
    }
    std::function<void()> clicked;

protected:
    void mousePressEvent(QMouseEvent* e) override {
        e->accept();
        if (e->button() == Qt::LeftButton && clicked) clicked();
    }
    void paintEvent(QPaintEvent* e) override {
        QLabel::paintEvent(e);   // the box
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QPointF c = QRectF(rect()).center();
        const double arm = width() * 0.2;
        p.setPen(QPen(underMouse() ? theme::current().textStrong : theme::current().heading, std::max(1.5, width() / 11.0), Qt::SolidLine, Qt::RoundCap,
                      Qt::RoundJoin));
        if (mark_ == Mark::Arrow) {   // a chevron, its weight centred: the tip a little right of the middle
            const double dx = arm * 0.55;
            p.drawPolyline(QPolygonF({c + QPointF(-dx, -arm), c + QPointF(dx, 0), c + QPointF(-dx, arm)}));
        } else {
            p.drawLine(c + QPointF(-arm, -arm), c + QPointF(arm, arm));
            p.drawLine(c + QPointF(-arm, arm), c + QPointF(arm, -arm));
        }
    }

private:
    Mark mark_;
};

// The sections by their keys, which are their English names (sectionShown()).
const char* const kSummarySections[] = {
    QT_TRANSLATE_NOOP("SummaryPage", "Hero"), QT_TRANSLATE_NOOP("SummaryPage", "Skills"),  QT_TRANSLATE_NOOP("SummaryPage", "Follower"),
    QT_TRANSLATE_NOOP("SummaryPage", "Config"), QT_TRANSLATE_NOOP("SummaryPage", "Gear"),  QT_TRANSLATE_NOOP("SummaryPage", "Slates"),
    QT_TRANSLATE_NOOP("SummaryPage", "Talents"), QT_TRANSLATE_NOOP("SummaryPage", "Pactspirits")};
QString sectionShown(const QString& tab) { return SummaryPage::tr(tab.toUtf8().constData()); }

QLabel* note(const QString& text) {
    auto* l = new QLabel(text);
    l->setStyleSheet("color: " + grey() + ";");
    l->setWordWrap(true);
    return l;
}

QLabel* subhead(const QString& text) {
    auto* l = new QLabel(text);
    l->setStyleSheet("color: " + grey() + "; font-weight: bold;");
    return l;
}

// Widgets in `columns` columns, left to right, top to bottom.
QGridLayout* gridOf(QVBoxLayout* box, int spacing = 2) {
    auto* grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(spacing);
    box->addLayout(grid);
    return grid;
}

// A captioned picture fills its cell (its caption wraps only when the cell is narrow); a bare one keeps its size.
void place(QGridLayout* grid, QWidget* w, int index, int columns, bool fill = true) {
    if (fill) grid->addWidget(w, index / columns, index % columns);
    else grid->addWidget(w, index / columns, index % columns, Qt::AlignLeft | Qt::AlignVCenter);
    grid->setColumnStretch(columns, fill ? 0 : 1);
    if (fill) grid->setColumnStretch(index % columns, 1);
}

QString number(double v) { return QString::number(v, 'g', 6); }

// How many columns the page's width takes (owner, 2026-12-06: two left wide gaps; Config in a fourth on a 1920 x 1080
// screen): four from 1300 px, three from 1150, two from 760.
int columnsFor(int width) { return width >= 1300 ? 4 : width >= 1150 ? 3 : width >= 760 ? 2 : 1; }

// The slate board, still and small; hovering a slate shows its card (`show` with the slate, its cell and the cell's
// place on the screen; `hide` when the pointer leaves it).
class SlateBoardView : public QLabel {
public:
    SlateBoardView(const QPixmap& board, int px, std::function<int(int, int)> slateAt) : px_(px), slateAt_(std::move(slateAt)) {
        setObjectName("summaryHover");
        setPixmap(board);
        setFixedSize(6 * px, 6 * px);
        setMouseTracking(true);
    }
    std::function<void(int, std::pair<int, int>, QRect)> show;
    std::function<void()> hide;

protected:
    void mouseMoveEvent(QMouseEvent* e) override { hover(e->position().toPoint()); }
    void enterEvent(QEnterEvent* e) override { hover(e->position().toPoint()); }
    void leaveEvent(QEvent*) override { off(); }
    void hideEvent(QHideEvent*) override { off(); }

private:
    void hover(QPoint at) {
        const int col = at.x() / px_, row = at.y() / px_;
        const int index = slateAt_(col, row);
        if (index < 0) return off();
        if (index == shown_ && std::pair{col, row} == cell_) return;
        shown_ = index;
        cell_ = {col, row};
        if (show) show(index, cell_, QRect(mapToGlobal(QPoint(col * px_, row * px_)), QSize(px_, px_)));
    }
    void off() {
        if (shown_ >= 0 && hide) hide();
        shown_ = -1;
    }
    int px_;
    std::function<int(int, int)> slateAt_;
    int shown_ = -1;
    std::pair<int, int> cell_{-1, -1};
};

// A talent page's mini tree: hovering a talent shows its card (`show` with its column and row), `hide` when the
// pointer leaves it.
class MiniTreeView : public QLabel {
public:
    MiniTreeView(const QPixmap& tree, std::function<std::pair<int, int>(QPointF)> cellAt) : cellAt_(std::move(cellAt)) {
        setObjectName("summaryHover");
        setPixmap(tree);
        setFixedSize(tree.deviceIndependentSize().toSize());
        setMouseTracking(true);
    }
    std::function<void(int, int)> show;
    std::function<void()> hide;

protected:
    void mouseMoveEvent(QMouseEvent* e) override { hover(e->position()); }
    void enterEvent(QEnterEvent* e) override { hover(e->position()); }
    void leaveEvent(QEvent*) override { off(); }
    void hideEvent(QHideEvent*) override { off(); }

private:
    void hover(QPointF at) {
        const std::pair<int, int> cell = cellAt_(at);
        if (cell.first < 0) return off();
        if (cell == shown_) return;
        shown_ = cell;
        if (show) show(cell.first, cell.second);
    }
    void off() {
        if (shown_.first >= 0 && hide) hide();
        shown_ = {-1, -1};
    }
    std::function<std::pair<int, int>(QPointF)> cellAt_;
    std::pair<int, int> shown_{-1, -1};
};

// The Summary bar's boxes: gold-edged chips on the panel colour, grey when unticked.
QString barStyle() {
    const theme::Tokens& t = theme::current();
    return QString("QFrame#summaryBar { background: transparent; }"
                   " QCheckBox { color: %1; font-weight: 600; spacing: 6px; padding: 3px 9px;"
                   "  border: 1px solid %2; border-radius: %8px;"
                   "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %3, stop:1 %4); }"
                   " QCheckBox:unchecked { color: %5; border-color: %6; }"
                   " QCheckBox:hover { border-color: %1; }"
                   " QCheckBox::indicator { width: 11px; height: 11px; border: 1px solid %7; border-radius: %9px;"
                   "  background: %4; }"
                   " QCheckBox::indicator:checked { background: %1; }")
        .arg(theme::css(t.tick), theme::css(t.tick, 170), theme::css(t.panelTop), theme::css(t.base), theme::css(t.muted),
             theme::css(t.border), theme::css(t.tick, 220))
        .arg(theme::radiusSmall() == 0 ? 0 : 5)
        .arg(std::min(2, theme::radiusSmall()));
}

QLabel* small(const QString& text) {
    auto* l = new QLabel(text);
    l->setStyleSheet("color: " + grey() + ";");
    return l;
}

} // namespace

// Config starts hidden (owner, 2026-12-06: not what a player looks for); a right-click shows it.
static const QStringList kHiddenAtFirst = {"Config"};

SummaryPage::SummaryPage(const Sources& sources, QWidget* parent) : QWidget(parent), src_(sources) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    scroll_ = new QScrollArea;
    scroll_->setObjectName("summaryScroll");
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    layout->addWidget(scroll_);
    itemCard_ = new ItemCardPopup(this);
    itemCard_->setObjectName("summaryItemCard");
    // The mouse goes through it: under the pointer it would take the hover away.
    itemCard_->setWindowFlag(Qt::WindowTransparentForInput);
    itemCard_->setWindowFlag(Qt::WindowDoesNotAcceptFocus);
    itemCard_->hide();
    dpsAsker_ = new DpsAsker(this);
    collapsed_ = QSettings().value("summaryCollapsed").toStringList();
    hidden_ = QSettings().contains("summaryHidden") ? QSettings().value("summaryHidden").toStringList() : kHiddenAtFirst;
    layout->insertWidget(0, buildBar());
    resizeTimer_ = new QTimer(this);
    resizeTimer_->setSingleShot(true);
    resizeTimer_->setInterval(120);
    connect(resizeTimer_, &QTimer::timeout, this, [this] {
        if (isVisible()) rebuild();
    });
    // The sections take the theme's colours when drawn: a theme or App style switch draws them again.
    theme::onChange(this, [this] {
        stale_ = true;
        if (isVisible()) rebuild();
    });
    dpsAsker_->done = [this] {
        if (itemHover_ && itemHover_->underMouse() && itemCard_->isVisible() && itemShow_) itemShow_();
    };
}

SummaryPage::~SummaryPage() { waitForDps(); }

// The parts of a build no section shows: a Custom modifier typed or a Config setting changed beside the Summary left it as it
// was, yet it was drawn again each time (35-80 ms, 2026-12-22). A part not named here draws it again.
nlohmann::json SummaryPage::partsShown() const {
    nlohmann::json parts = *build_;
    if (!parts.is_object()) return parts;
    for (const char* unseen : {"extra_lines", "notes", "dummy_tests", "loadouts", "_comment", "reported"}) parts.erase(unseen);
    if (sectionHidden("Config")) parts.erase("config");
    return parts;
}

void SummaryPage::setBuild(const nlohmann::json* build) {
    build_ = build;
    stale_ = stale_ || !build_ || !drawnFrom_ || *drawnFrom_ != partsShown();
    if (!isVisible()) return;
    if (stale_) rebuild();
    else hideCards();   // an open card's DPS lines are the build's before
}

void SummaryPage::setDpsFunction(std::function<double(const nlohmann::json&)> dps) { dpsAsker_->setDps(std::move(dps)); }

void SummaryPage::waitForDps() { dpsAsker_->wait(); }

void SummaryPage::refreshNow() { rebuild(); }

void SummaryPage::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    if (stale_) rebuild();
}

void SummaryPage::hideEvent(QHideEvent* e) {
    hideCards();
    QWidget::hideEvent(e);
}

// A new size: new columns and scale once the resizing pauses.
void SummaryPage::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    stale_ = true;
    if (isVisible()) resizeTimer_->start();
}

void SummaryPage::hideCards() {
    itemHover_ = nullptr;
    itemShow_ = nullptr;
    itemCard_->hide();
    SkillCard::hideNow();
    if (src_.hero) src_.hero->hideHoverCard();
    if (src_.talents) src_.talents->hideSummaryCard();
    if (src_.pacts) src_.pacts->hideSummaryCard();
    if (src_.follower) src_.follower->hideSkillCard();
}

QWidget* SummaryPage::buildContent() {
    auto* content = new QWidget;
    content->setObjectName("summaryContent");
    QFont f = QWidget::font();
    f.setPointSizeF(f.pointSizeF() * scale_);
    content->setFont(f);
    // Three columns: Hero, Skills, Follower and Config; Gear and Slates; Talents and Pactspirits; four: Config in its
    // own column after them. Two: the Gear's column takes the second's too. One: all of them in that order. Each column
    // is as wide as its widest section; the space left goes to the right.
    auto* columns = new QHBoxLayout(content);
    columns->setContentsMargins(px(8), px(8), px(8), px(8));
    columns->setSpacing(px(10));
    gearTiles_.clear();
    talentRows_ = 0;
    talentGrow_ = 0;
    std::vector<QVBoxLayout*> cols;
    for (int c = 0; c < columns_; ++c) {
        cols.push_back(new QVBoxLayout);
        columns->addLayout(cols.back());
    }
    if (columns_ <= 2) columns->setStretch(columns_ - 1, 1);   // narrow: the last column fills
    else columns->addStretch(1);
    const bool wide = columns_ >= 3;
    QVBoxLayout* first = cols[0];
    // Wide: Gear and Slates second, Talents and Pactspirits third (owner, 2026-12-06).
    QVBoxLayout* third = cols[wide ? 1 : columns_ - 1];
    QVBoxLayout* second = wide ? cols[2] : third;
    if (build_) {
        // Hidden sections are left out (a right-click shows them again).
        auto add = [this](const char* tab, void (SummaryPage::*addSection)(QVBoxLayout*), QVBoxLayout* column) {
            if (!sectionHidden(tab)) (this->*addSection)(column);
        };
        add("Hero", &SummaryPage::addHero, first);
        add("Skills", &SummaryPage::addSkills, first);
        add("Follower", &SummaryPage::addFollower, first);
        if (columns_ != 4) add("Config", &SummaryPage::addConfig, first);
        add("Gear", &SummaryPage::addGear, third);
        if (wide) add("Slates", &SummaryPage::addSlates, third);
        add("Talents", &SummaryPage::addTalents, second);
        add("Pactspirits", &SummaryPage::addPacts, second);
        if (!wide) add("Slates", &SummaryPage::addSlates, third);
        if (columns_ == 4) add("Config", &SummaryPage::addConfig, cols[3]);
        if (hidden_.size() == static_cast<int>(std::size(kSummarySections)))
            first->addWidget(note(tr("Every section is hidden: tick them in the bar above to show them again.")));
        if (wide) {
            evenTalents(columns, cols, second, third);
            std::vector<QVBoxLayout*> others;
            for (QVBoxLayout* c : cols)
                if (c != third) others.push_back(c);
            growGear(third, others);
        }
    }
    for (QVBoxLayout* c : cols) c->addStretch(1);
    return content;
}

// How much bigger the mini trees could be (talentGrow_, in sizes at scale 1) for the Talents and Pactspirits column to
// be as tall as the Hero's and Config's (owner, 2026-12-06: all columns the same height), within the page's width.
void SummaryPage::evenTalents(QHBoxLayout* columns, const std::vector<QVBoxLayout*>& cols, QVBoxLayout* talents, QVBoxLayout* gear) {
    talentGrow_ = 0;
    if (talentRows_ <= 0) return;
    int target = 0;
    for (QVBoxLayout* c : cols)
        if (c != talents && c != gear) target = std::max(target, c->sizeHint().height());
    const int short_ = target - talents->sizeHint().height();
    const int spare = room_.width() - columns->sizeHint().width();
    if (short_ <= 0 || spare <= 0) return;
    // A tree is 6.8 talents tall (its ruler and five rows) and 8.54 wide (seven columns).
    const double byHeight = short_ / (talentRows_ * 6.8), byWidth = spare / (talentAcross_ * 8.54);
    talentGrow_ = std::min(byHeight, byWidth) / scale_;
}

// The page at its natural size first; when it leaves room both ways, again scaled up to fill the page (owner,
// 2026-12-06: a 4K screen left most of it empty), at most twice the size.
void SummaryPage::rebuild() {
    stale_ = false;
    drawnFrom_ = build_ ? std::make_unique<nlohmann::json>(partsShown()) : nullptr;
    hideCards();
    const int at = scroll_->verticalScrollBar()->value();
    columns_ = columnsFor(width());
    scale_ = 1.0;
    talentExtra_ = 0;
    room_ = scroll_->maximumViewportSize();
    QWidget* content = buildContent();
    const QSize natural = content->sizeHint();
    const QSize room = room_;
    if (natural.width() > 0 && natural.height() > 0) {
        // A little short of the room: text does not grow exactly with its font size.
        const double fit = std::min(2.0, 0.97 * std::min(double(room.width()) / natural.width(), double(room.height()) / natural.height()));
        if (fit > 1.05) {
            delete content;
            scale_ = fit;
            content = buildContent();
            // Wrapped text does not grow in step with the scale: when the scaled page overflows, scale back by its excess.
            const QSize scaled = content->sizeHint();
            const double over = std::max(double(scaled.width()) / room.width(), double(scaled.height()) / room.height());
            if (over > 1.0) {
                delete content;
                scale_ = std::max(1.0, fit / over * 0.98);
                content = buildContent();
            }
        }
    }
    // Then the mini trees grow into the room left, up to 1.7 times their size, to even the columns.
    if (talentGrow_ > 0.5) {
        delete content;
        talentExtra_ = std::min(talentGrow_, 28 * 0.7);
        content = buildContent();
    }
    scroll_->setWidget(content);   // deletes the previous content
    scroll_->verticalScrollBar()->setValue(at);
}

QVBoxLayout* SummaryPage::section(QVBoxLayout* column, const QString& tab, const QString& linkColour) {
    const QString title = sectionShown(tab);
    auto* box = new QFrame;
    box->setObjectName("summarySection");
    box->setProperty("tab", tab);
    // The game's deep blue with a rounded gold edge, as the Config tab's boxes (owner, 2026-12-06: tried on every section).
    // Its colours are the theme's panel and gold (the page is drawn again on a theme switch).
    const theme::Tokens& t = theme::current();
    box->setStyleSheet(QString("QFrame#summarySection, QFrame#summaryConfig { background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
                               " stop:0 %2, stop:1 %3); border: 1px solid %4; border-radius: %1px; }"
                               " QLabel { color: %5; background: transparent; }")
                           .arg(theme::radius() == 0 ? 0 : px(8))
                           .arg(theme::css(t.panelTop), theme::css(t.base), theme::css(t.gold, 170), theme::css(t.text)));
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(8, 6, 8, 8);
    v->setSpacing(4);
    // The title bar (owner, 2026-12-06: sections can be folded away): a fold mark, the title, and the arrow that opens
    // the tab.
    const bool folded = sectionCollapsed(tab);
    const QString colour = linkColour.isEmpty() ? theme::css(theme::current().heading) : linkColour;
    QFont f = QWidget::font();
    f.setBold(true);
    f.setPointSizeF(QWidget::font().pointSizeF() * 1.15 * scale_);
    auto* head = new SectionHeader;
    head->setObjectName("summaryHeader");
    head->setProperty("tab", tab);
    head->setCursor(Qt::PointingHandCursor);
    head->setToolTip((folded ? tr("Expand %1") : tr("Collapse %1")).arg(title));
    auto* bar = new QHBoxLayout(head);
    bar->setContentsMargins(0, 0, 0, 0);
    bar->setSpacing(px(5));
    auto* mark = new QLabel(folded ? QString::fromUtf8("▸") : QString::fromUtf8("▾"));
    mark->setObjectName("summaryToggle");
    auto* name = new QLabel(title.toHtmlEscaped());
    for (QLabel* l : {mark, name}) {
        l->setFont(f);
        l->setStyleSheet("color: " + colour + ";");
        l->setAttribute(Qt::WA_TransparentForMouseEvents);
        bar->addWidget(l);
    }
    // At the bar's right (owner, 2026-12-06): a boxed arrow that opens the tab and a boxed x that hides the section.
    bar->addStretch(1);
    auto* link = new BarBox(BarBox::Mark::Arrow, px(20));
    link->setObjectName("summaryJump");
    link->setProperty("tab", tab);
    link->setToolTip(tr("Open the %1 tab").arg(title));
    link->clicked = [this, tab] { QMetaObject::invokeMethod(this, [this, tab] { emit jump(tab); }, Qt::QueuedConnection); };
    connect(link, &QLabel::linkActivated, this, [this](const QString& to) { emit jump(to); });
    bar->addWidget(link);
    auto* close = new BarBox(BarBox::Mark::Close, px(20));
    close->setObjectName("summaryClose");
    close->setProperty("tab", tab);
    close->setToolTip(tr("Hide %1 (tick it in the bar above to show it again)").arg(title));
    close->clicked = [this, tab] { QMetaObject::invokeMethod(this, [this, tab] { setSectionHidden(tab, true); }, Qt::QueuedConnection); };
    bar->addWidget(close);
    // Queued: the click's title bar is deleted by the page being drawn again.
    head->clicked = [this, tab] {
        QMetaObject::invokeMethod(this, [this, tab] { setSectionCollapsed(tab, !sectionCollapsed(tab)); }, Qt::QueuedConnection);
    };
    v->addWidget(head);
    auto* body = new QWidget;
    body->setObjectName("summaryBody");
    auto* inner = new QVBoxLayout(body);
    inner->setContentsMargins(0, 0, 0, 0);
    inner->setSpacing(4);
    v->addWidget(body);
    if (folded) body->hide();   // only once in the box: shown with no parent it would be a window of its own
    column->addWidget(box);
    return inner;
}

bool SummaryPage::sectionCollapsed(const QString& tab) const { return collapsed_.contains(tab); }
bool SummaryPage::sectionHidden(const QString& tab) const { return hidden_.contains(tab); }

// Folded and hidden sections are the player's own, kept in the app's settings for every build (owner, 2026-12-06).
void SummaryPage::saveLayout() {
    for (QCheckBox* box : showBoxes_) {   // the bar follows a section hidden by its x
        const QSignalBlocker quiet(box);
        box->setChecked(!sectionHidden(box->property("tab").toString()));
    }
    QSettings settings;
    settings.setValue("summaryCollapsed", collapsed_);
    settings.setValue("summaryHidden", hidden_);
    stale_ = true;
    if (isVisible()) rebuild();
}

void SummaryPage::setSectionCollapsed(const QString& tab, bool on) {
    collapsed_.removeAll(tab);
    if (on) collapsed_ << tab;
    saveLayout();
}

void SummaryPage::setSectionHidden(const QString& tab, bool on) {
    hidden_.removeAll(tab);
    if (on) hidden_ << tab;
    saveLayout();
}

void SummaryPage::resetSections() {
    collapsed_.clear();
    hidden_ = kHiddenAtFirst;
    saveLayout();
}

void SummaryPage::showAllSections() {
    hidden_.clear();
    saveLayout();
}

// A right-click: fold, unfold or hide the section under the pointer, fold or unfold them all, show hidden ones again.
void SummaryPage::contextMenuEvent(QContextMenuEvent* e) {
    QMenu menu(this);
    menu.setObjectName("summaryMenu");
    menu.addAction(tr("Collapse all"), this, [this] {
        collapsed_.clear();
        for (const char* tab : kSummarySections) collapsed_ << tab;
        saveLayout();
    });
    menu.addAction(tr("Expand all"), this, [this] {
        collapsed_.clear();
        saveLayout();
    });
    menu.exec(e->globalPos());
}

// The bar above the sections (owner, 2026-12-06): one box per section, ticked while it shows; unticking hides it.
QWidget* SummaryPage::buildBar() {
    auto* bar = new QFrame;
    bar->setObjectName("summaryBar");
    theme::onChange(bar, [bar] { bar->setStyleSheet(barStyle()); });
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(8, 6, 8, 0);
    row->setSpacing(6);
    for (const char* tab : {"Hero", "Skills", "Follower", "Gear", "Slates", "Talents", "Pactspirits", "Config"}) {
        auto* box = new QCheckBox(sectionShown(tab));
        box->setObjectName("summaryShow");
        box->setProperty("tab", QString(tab));
        box->setCursor(Qt::PointingHandCursor);
        box->setToolTip(tr("Show or hide %1 on the Summary").arg(sectionShown(tab)));
        box->setChecked(!sectionHidden(tab));
        connect(box, &QCheckBox::toggled, this, [this, tab](bool on) { setSectionHidden(tab, !on); });
        row->addWidget(box);
        showBoxes_.push_back(box);
    }
    row->addStretch(1);
    return bar;
}

QWidget* SummaryPage::placeholder(int size, const QString& text) {
    return chip(emptySlot(px(size), devicePixelRatioF()), size, text.isEmpty() ? QString() : "<span style=\"color:" + grey() + ";\">" + text.toHtmlEscaped() + "</span>",
                nullptr, nullptr);
}

QWidget* SummaryPage::chip(const QPixmap& picture, int size, const QString& text, std::function<void(QWidget*)> show,
                           std::function<void()> hide, const QString& badge) {
    auto* c = new HoverChip(picture, px(size), text, badge);
    if (!show) c->setObjectName("summaryPicture");   // a heading's picture: no card
    c->show = std::move(show);
    c->hide = std::move(hide);
    return c;
}

// The hero and trait tree (with the shorthand players use); each picked trait with its level, and beside it the memory
// that levels it, on its rarity's colour.
void SummaryPage::addHero(QVBoxLayout* column) {
    QVBoxLayout* v = section(column, "Hero");
    const nlohmann::json traits = build_->value("traits", nlohmann::json::object());
    const std::string tree = traits.is_object() ? traits.value("tree", "") : "";
    const QStringList hero = qs(build_->value("hero", "")).split('|');
    if (tree.empty()) {   // empty slots where the hero, its traits and memories go (owner, 2026-12-06)
        v->addWidget(placeholder(48, tr("No hero chosen")));
        QGridLayout* grid = gridOf(v, 2);
        grid->setHorizontalSpacing(8);
        for (int r = 0; r < 4; ++r) {
            grid->addWidget(placeholder(32, {}), r, 0);
            grid->addWidget(small(QString::fromUtf8("→")), r, 1);
            grid->addWidget(placeholder(32, {}), r, 2);
        }
        grid->setColumnStretch(3, 1);
        return;
    }
    QString text = "<b>" + (src_.hero ? src_.hero->treeTitle(tree) : qs(tree)).toHtmlEscaped() + "</b>";
    const QString heroName = hero.last() == "Pin" ? QString("Bing") : lang::name(hero.last());   // tlidb names Bing "Pin"
    text += "<br>" + heroName.toHtmlEscaped();
    if (hero.size() > 1 && !hero.first().isEmpty()) text += " &middot; " + lang::name(hero.first()).toHtmlEscaped();
    text += " &middot; " + tr("Level %1").arg(build_->value("character_level", 0));
    v->addWidget(chip(heroImage(tree), 48, text, nullptr, nullptr));
    HeroEditor* editor = src_.hero;
    auto hide = [editor] { editor->hideHoverCard(); };
    std::map<int, HeroEditor::WornMemory> memories;
    for (const HeroEditor::WornMemory& m : editor->wornMemories()) memories[m.slot] = m;
    const qreal dpr = devicePixelRatioF();
    QGridLayout* grid = gridOf(v, 2);
    grid->setHorizontalSpacing(8);
    int r = 0;
    for (const auto& n : traits.value("nodes", nlohmann::json::array())) {
        const QString name = qs(n.value("name", ""));
        if (name.isEmpty()) continue;
        // A switched-off base trait and the picks that go with it: dimmed, as on the Hero tab's board.
        const bool off = editor->baseTraitOff();
        QWidget* traitChip = chip(heroTraitImage(tree, name.toStdString()), 32, off ? tr("Off") : tr("Lv. %1").arg(n.value("level", 1)),
                                  [editor, name](QWidget* w) { editor->showTraitCardAt(name, globalRect(w)); }, hide);
        if (off) {
            auto* fade = new QGraphicsOpacityEffect(traitChip);
            fade->setOpacity(0.45);
            traitChip->setGraphicsEffect(fade);
        }
        grid->addWidget(traitChip, r, 0);
        const auto m = memories.find(editor->memorySlotFor(name));
        if (m != memories.end()) {
            grid->addWidget(small(QString::fromUtf8("→")), r, 1);
            const int slot = m->second.slot;
            grid->addWidget(chip(roundIcon(m->second.picture, px(32), m->second.colour, m->second.colour.lighter(150), dpr, 0.16), 32,
                                 m->second.level > 0 ? tr("Lv. %1").arg(m->second.level) : QString(),
                                 [editor, slot](QWidget* w) { editor->showMemoryCardAt(slot, globalRect(w)); }, hide),
                            r, 2);
        }
        ++r;
    }
    grid->setColumnStretch(3, 1);
}

// Each Active and Passive skill: its name, then its picture and its supports', joined in a chain.
void SummaryPage::addSkills(QVBoxLayout* column) {
    QVBoxLayout* v = section(column, "Skills");
    const nlohmann::json skills = build_->value("skills", nlohmann::json::object());
    SkillsEditor* editor = src_.skills;
    const nlohmann::json& skillData = *src_.skillData;
    auto cardOf = [&skillData](const std::string& name) { return skillData.contains(name) ? &skillData[name] : nullptr; };
    auto hide = [] { SkillCard::hideCard(); };
    const qreal dpr = devicePixelRatioF();
    const QColor fill(28, 34, 48), ring(120, 132, 156);
    // Greyed out where it does nothing, as on the Skills tab.
    const auto shownIcon = [](const QPixmap& icon, const QString& greyed) { return greyed.isEmpty() ? icon : greyIcon(icon); };
    bool any = false;
    for (const std::string kind : {"active", "passive"}) {
        const nlohmann::json list = skills.is_object() ? skills.value(kind, nlohmann::json::array()) : nlohmann::json::array();
        QGridLayout* grid = nullptr;
        for (int i = 0; i < static_cast<int>(list.size()); ++i) {
            if (!list[i].is_object() || list[i].value("name", "").empty()) continue;
            if (!grid) {
                v->addWidget(subhead(kind == "active" ? tr("Active") : tr("Passive")));
                grid = gridOf(v, 3);
                grid->setHorizontalSpacing(10);
                grid->setColumnStretch(2, 1);
            }
            any = true;
            const std::string name = list[i].value("name", "");
            auto* label = new QLabel(kind == "active" && i == 0 ? "<b>" + lang::skill(qs(name)).toHtmlEscaped() + "</b>" : lang::skill(qs(name)).toHtmlEscaped());
            const int r = grid->rowCount();
            grid->addWidget(label, r, 0);
            auto* chain = new LinkedRow;
            chain->add(chip(roundIcon(shownIcon(skillIcon(cardOf(name), qs(name)), editor->skillGreyReason(kind, i)), px(34), fill, QColor(214, 162, 30), dpr), 34, {},
                            [editor, kind, i](QWidget* w) { editor->showSummaryCard(kind, i, -1, globalRect(w), w->screen()); }, hide));
            const nlohmann::json sups = list[i].value("supports", nlohmann::json::array());
            for (int s = 0; s < static_cast<int>(sups.size()); ++s) {
                if (!sups[s].is_object() || sups[s].value("name", "").empty()) continue;
                const std::string sup = sups[s].value("name", "");
                chain->add(chip(roundIcon(shownIcon(skillIcon(cardOf(sup), qs(sup)), editor->supportGreyReason(kind, i, s)), px(26), fill, ring, dpr), 26, {},
                                [editor, kind, i, s](QWidget* w) { editor->showSummaryCard(kind, i, s, globalRect(w), w->screen()); }, hide));
            }
            chain->finish();
            grid->addWidget(chain, r, 1);
        }
    }
    if (any) return;
    // No skills: the five Active and four Passive slots, empty.
    for (const auto& [kind, count] : {std::pair{tr("Active"), 5}, std::pair{tr("Passive"), 4}}) {
        v->addWidget(subhead(kind));
        QGridLayout* grid = gridOf(v, 3);
        grid->setHorizontalSpacing(10);
        grid->setColumnStretch(2, 1);
        for (int r = 0; r < count; ++r) {
            grid->addWidget(small(tr("Empty slot")), r, 0);
            grid->addWidget(placeholder(34, {}), r, 1);
        }
    }
}

// The follower with its innate skill beside it, and the two equipped skills under them.
void SummaryPage::addFollower(QVBoxLayout* column) {
    QVBoxLayout* v = section(column, "Follower");
    FollowerEditor* editor = src_.follower;
    const QString name = editor->followerName();
    const QStringList skills = editor->slotSkills();
    const bool none = skills.isEmpty() && (name.isEmpty() || name == FollowerEditor::tr("No follower"));
    // Each skill's picture with its label over its name (owner, 2026-12-06: labels beside the names wrapped them over
    // four lines and the page no longer fit); the innate one's name on one line, beside the follower.
    const QString labels[] = {tr("Innate Follower skill"), tr("Follower Skill 1"), tr("Follower Skill 2")};
    auto skill = [this, editor, &skills, &labels](int k) {
        const QString label = QString("<span style=\"color:" + grey() + ";\">%1</span><br>").arg(labels[k]);
        QWidget* c = k >= skills.size() || skills[k].isEmpty()
                         ? chip(emptySlot(px(28), devicePixelRatioF()), 28, label + "<span style=\"color:" + grey() + ";\">" + tr("Empty") + "</span>", nullptr, nullptr)
                         : chip(followerSkillImage(skills[k].toStdString()), 28, label + lang::skill(skills[k]).toHtmlEscaped(),
                                [editor, k](QWidget* w) { editor->showSkillCardAt(k, globalRect(w)); }, [editor] { editor->hideSkillCard(); });
        if (k == 0)
            for (QLabel* l : c->findChildren<QLabel*>()) l->setWordWrap(false);
        return c;
    };
    // The follower with its innate skill beside it, and the two equipped skills side by side under them (owner,
    // 2026-12-06); empty slots when there is none.
    auto* top = new QHBoxLayout;
    top->setSpacing(12);
    top->addWidget(none ? placeholder(40, FollowerEditor::tr("No follower")) : chip(editor->followerPortrait(), 40, "<b>" + name.toHtmlEscaped() + "</b>", nullptr, nullptr));
    top->addWidget(skill(0));
    top->addStretch(1);
    v->addLayout(top);
    auto* equipped = new QHBoxLayout;
    equipped->setSpacing(12);
    // Each takes half the section's width, so their names wrap only where the width runs out (owner, 2026-12-06).
    for (int k = 1; k <= 2; ++k) {
        QWidget* c = skill(k);
        c->setSizePolicy(QSizePolicy::Expanding, c->sizePolicy().verticalPolicy());
        equipped->addWidget(c, 1, Qt::AlignTop);
    }
    v->addLayout(equipped);
}

// The Config settings the build sets (a switch turned on or off, a value typed, the enemy's), as the Config tab words
// them, in its blue and gold.
void SummaryPage::addConfig(QVBoxLayout* column) {
    QVBoxLayout* v = section(column, "Config");
    QWidget* box = v->parentWidget()->parentWidget();   // the section's box (v is its body's)
    box->setObjectName("summaryConfig");
    box->setStyleSheet(box->styleSheet() + " QLabel#configName { color: " + theme::css(theme::current().text) + "; } QLabel#configSet { color: " +
                       theme::css(theme::current().heading) + "; font-weight: 600; }");
    box->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    column->setAlignment(box, Qt::AlignLeft);
    const nlohmann::json cfg = build_->value("config", nlohmann::json::object());
    std::vector<std::pair<QString, QString>> rows;
    if (cfg.is_object()) {
        for (const auto& [key, on] : {std::pair{"flags", tr("On")}, std::pair{"flags_off", tr("Off")}})
            for (const auto& f : cfg.value(key, nlohmann::json::array()))
                if (f.is_string() && !configNameIsInternal(f.get<std::string>(), true))
                    rows.emplace_back(configLabelShown(f.get<std::string>(), describeConfig(f.get<std::string>(), true).label), on);
        const nlohmann::json vars = cfg.value("vars", nlohmann::json::object()), enemy = cfg.value("enemy", nlohmann::json::object());
        for (const auto& [name, value] : vars.items()) {
            if (!value.is_number() || configNameIsInternal(name, false)) continue;
            const ConfigEntry e = describeConfig(name, false);
            rows.emplace_back(configLabelShown(name, e.label), number(value.get<double>()) + (e.kind == ConfigKind::Percent ? "%" : ""));
        }
        for (const auto& [key, value] : enemy.items()) {
            const QString label = enemySettingLabel(key);
            if (value.is_number()) rows.emplace_back(label.isEmpty() ? qs(key) : configLabelShown(key, label), number(value.get<double>()));
        }
    }
    if (rows.empty()) {
        v->addWidget(note(tr("Every setting at its default")));
        return;
    }
    auto* grid = gridOf(v, 3);
    grid->setHorizontalSpacing(10);
    for (int r = 0; r < static_cast<int>(rows.size()); ++r) {
        auto* label = new QLabel(rows[r].first);
        label->setObjectName("configName");
        grid->addWidget(label, r, 0);
        auto* value = new QLabel(rows[r].second);
        value->setObjectName("configSet");
        grid->addWidget(value, r, 1, Qt::AlignLeft | Qt::AlignTop);
    }
}

void SummaryPage::showItemCard(QWidget* hovered, const QString& key, std::function<ItemCard()> make, std::function<DpsAsk()> ask,
                               QRect anchor) {
    itemHover_ = hovered;
    itemShow_ = [this, hovered, key, anchor, make = std::move(make), ask = std::move(ask)] {
        ItemCard card = make();
        if (dpsAsker_->dps() && build_) {
            const std::optional<DpsLines> lines = dpsAsker_->ask(*build_, key, ask);
            if (!lines) card.notes << "<i>" + tr("Working out the DPS...") + "</i>";
            else if (!lines->empty()) card.notes << dpsLinesHtml(*lines);
        }
        if (src_.gear) itemCard_->setDetails(src_.gear->detailsView());
        itemCard_->showCard(card, anchor.isNull() ? globalRect(hovered) : anchor);
    };
    itemShow_();
}

// The worn items as small tiles laid out as the Gear tab's slots (two columns), each with its card and what taking
// it off would change.
void SummaryPage::addGear(QVBoxLayout* column) {
    QVBoxLayout* v = section(column, "Gear");
    GearEditor* gear = src_.gear;
    // Centred in the section (owner, 2026-12-06: the slate board below is wider and left a gap on the right).
    auto* row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    auto* grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(4);
    row->addStretch(1);
    row->addLayout(grid);
    row->addStretch(1);
    v->addLayout(row);
    int i = 0;
    for (const QString& slot : GearEditor::wornSlots()) {
        auto* tile = new ItemTile;
        gearTiles_.push_back(tile);
        tile->setObjectName("summaryGear");
        tile->setFixedSize(px(66), px(90));
        tile->setDraggable(false);
        tile->setAcceptsDrops(false);
        gear->fillWornTile(tile, slot);
        const long long id = gear->wornId(slot);
        tile->setToolTip(id ? QString() : GearEditor::tr(slot.toUtf8()));
        if (id)
            connect(tile, &ItemTile::hovered, this, [this, tile, gear, slot, id] {
                showItemCard(tile, "gear:" + slot, [gear, id] { return gear->shownCard(id); }, [gear, slot] { return gear->takeOffAsk(slot); });
            });
        connect(tile, &ItemTile::left, this, [this] {
            itemHover_ = nullptr;
            itemCard_->hide();
        });
        grid->addWidget(tile, i / 2, i % 2);
        ++i;
    }
}

// With Gear and Slates in a column of their own, the gear tiles grow until that column is as tall as the tallest other
// one (owner, 2026-12-06: it ended well short of them), up to 1.6 times their size and no wider than the column was.
void SummaryPage::growGear(QVBoxLayout* gearColumn, const std::vector<QVBoxLayout*>& others) {
    if (gearTiles_.empty()) return;
    int target = 0;
    for (QVBoxLayout* c : others) target = std::max(target, c->sizeHint().height());
    const int rows = (static_cast<int>(gearTiles_.size()) + 1) / 2;
    const int extra = target - gearColumn->sizeHint().height();
    if (extra <= rows) return;
    // No wider than the column already is (the slate board sets it): the section's margins and the tiles' gap aside.
    const int widest = (gearColumn->sizeHint().width() - 16 - 4) / 2;
    const int h = std::min({px(90) + extra / rows, px(90 * 1.6), widest * 90 / 66});
    if (h <= px(90)) return;
    const int w = h * 66 / 90;
    for (ItemTile* t : gearTiles_) t->setFixedSize(w, h);
}

void SummaryPage::addTalents(QVBoxLayout* column) {
    QVBoxLayout* v = section(column, "Talents");
    const nlohmann::json pages = build_->value("talents", nlohmann::json::array());
    // The pages two by two (owner, 2026-12-06: mini trees, with the room Config left).
    auto* grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(px(14));
    grid->setVerticalSpacing(px(8));
    v->addLayout(grid);
    int shown = 0;
    for (int page = 0; pages.is_array() && page < static_cast<int>(pages.size()) && page < 4; ++page)
        if (pages[page].is_object() && !pages[page].value("board", "").empty()) {
            auto* box = new QVBoxLayout;
            box->setSpacing(2);
            addTalentPage(box, page, pages[page]);
            box->addStretch(1);
            grid->addLayout(box, shown / 2, shown % 2);
            ++shown;
        }
    grid->setColumnStretch(2, 1);
    talentRows_ = (shown + 1) / 2;
    talentAcross_ = std::min(shown, 2);
    const bool any = shown > 0;
    if (!any)   // the four pages' places, empty, with their core talent slots (two on the first page)
        for (int page = 0; page < 4; ++page) {
            auto* head = new QHBoxLayout;
            head->setSpacing(4);
            head->addWidget(placeholder(28, page == 0 ? tr("No talent page") : tr("Empty")));
            for (int c = 0; c < (page == 0 ? 2 : 1); ++c) head->addWidget(placeholder(30, {}));
            head->addStretch(1);
            v->addLayout(head);
        }
}

// A talent page: its god or profession with the points spent and its core talents, then its mini tree.
void SummaryPage::addTalentPage(QVBoxLayout* box, int page, const nlohmann::json& panel) {
    const std::string slug = panel.value("board", "");
    QString name = qs(slug).replace('_', ' ');
    if (src_.boards)
        for (const auto& b : *src_.boards)
            if (b.value("slug", "") == slug) name = qs(b.value("name", slug));
    int points = 0;
    for (const auto& n : panel.value("nodes", nlohmann::json::array()))
        if (n.is_array() && n.size() > 2 && n[2].is_number()) points += n[2].get<int>();
    TalentEditor* editor = src_.talents;
    auto hide = [editor] { editor->hideSummaryCard(); };
    // The core talents on the page's own line, right after its name (owner, 2026-12-06).
    auto* head = new QHBoxLayout;
    head->setSpacing(4);
    QWidget* title = chip(boardImage(slug), 28, "<b>" + lang::name(name).toHtmlEscaped() + "</b><br><span style=\"color:" + grey() + ";\">" + tr("%1 points").arg(points) + "</span>",
                          nullptr, nullptr);
    for (QLabel* l : title->findChildren<QLabel*>()) l->setWordWrap(false);   // the name, its points under it, the cores after
    head->addWidget(title);
    for (const auto& [tier, core] : editor->summaryCores(page)) {
        if (core.isEmpty()) {   // no core talent chosen: an empty slot with a +, as the Talents tab shows it
            QWidget* empty = chip(emptySlot(px(30), devicePixelRatioF()), 30, {}, nullptr, nullptr);
            empty->setToolTip(tr("No core talent chosen"));
            head->addWidget(empty);
            continue;
        }
        head->addWidget(chip(coreTalentImage(slug, core.toStdString()), 30, {},
                             [editor, page, tier](QWidget* w) { editor->showSummaryCard(page, -1, tier, w); }, hide));
    }
    head->addStretch(1);
    box->addLayout(head);
    // The page's mini tree: where its points go, its links and its points ruler, to path by at a glance.
    const int node = px(28 + talentExtra_);
    auto* tree = new MiniTreeView(editor->miniTree(page, node, devicePixelRatioF()),
                                  [editor, page, node](QPointF at) { return editor->miniCell(page, at, node); });
    tree->show = [editor, page, tree](int col, int row) { editor->showSummaryCard(page, col, row, tree); };
    tree->hide = hide;
    for (const TalentEditor::SummaryTalent& t : editor->summaryTalents(page)) {   // the window check's: an allocated talent
        tree->setProperty("hoverPoint", TalentEditor::miniCentre(t.col, t.row, node).toPoint());
        break;
    }
    box->addWidget(tree, 0, Qt::AlignLeft);
}

// The slate board as the Slates tab draws it, small and still; hovering a slate shows its card and what taking it off
// the board would change.
void SummaryPage::addSlates(QVBoxLayout* column) {
    QVBoxLayout* v = section(column, "Slates");
    SlateEditor* editor = src_.slates;
    const int kCell = px(34);
    if (editor->boardSlates().empty()) {   // the empty board
        auto* board = new QLabel;
        board->setObjectName("summaryPicture");
        board->setPixmap(editor->boardPicture(kCell));
        board->setFixedSize(6 * kCell, 6 * kCell);
        board->setToolTip(tr("No slates on the board"));
        v->addWidget(board, 0, Qt::AlignLeft);
        return;
    }
    auto* board = new SlateBoardView(editor->boardPicture(kCell), kCell, [editor](int c, int r) { return editor->slateAtCell(c, r); });
    for (int r = 0; r < 6 && !board->property("hoverPoint").isValid(); ++r)
        for (int c = 0; c < 6; ++c)
            if (editor->slateAtCell(c, r) >= 0) {
                board->setProperty("hoverPoint", QPoint(c * kCell + kCell / 2, r * kCell + kCell / 2));   // the window check's
                break;
            }
    board->show = [this, editor, board](int index, std::pair<int, int> cell, QRect at) {
        showItemCard(board, QString("slate:%1").arg(index), [editor, index, cell] { return editor->slateCard(index, cell); },
                     [editor, index] { return editor->takeOffAsk(index); }, at);
    };
    board->hide = [this] {
        itemHover_ = nullptr;
        itemCard_->hide();
    };
    v->addWidget(board, 0, Qt::AlignLeft);
}

// Each Pactspirit with its level, then its whole chain from the portrait: Micro, Micro, Medium three times, the major
// node, and an Undetermined Fate with its extra slots when it has one; a Fate shows in the node it fills.
void SummaryPage::addPacts(QVBoxLayout* column) {
    QVBoxLayout* v = section(column, "Pactspirits");
    PactEditor* editor = src_.pacts;
    std::map<int, std::vector<PactEditor::SummaryPlace>> byPact;
    for (const PactEditor::SummaryPlace& p : editor->summaryPlaces()) byPact[p.pick.pact].push_back(p);
    if (byPact.empty()) {   // three Pactspirit slots and their chains, empty
        for (int pact = 0; pact < 3; ++pact) {
            v->addWidget(placeholder(34, pact == 0 ? tr("No Pactspirits") : tr("Empty")));
            auto* chain = new LinkedRow;
            for (const int size : {22, 22, 28, 28, 28, 32}) chain->add(placeholder(size, {}));
            chain->finish();
            v->addWidget(chain);
        }
        return;
    }
    auto hide = [editor] { editor->hideSummaryCard(); };
    const qreal dpr = devicePixelRatioF();
    for (const auto& [pact, places] : byPact) {
        LinkedRow* chain = nullptr;
        for (const PactEditor::SummaryPlace& p : places) {
            const PactEditor::Pick pick = p.pick;
            auto show = [editor, pick](QWidget* w) { editor->showSummaryCard(pick, w); };
            if (pick.part == PactEditor::Part::Portrait) {
                v->addWidget(chip(p.picture, 34, "<b>" + p.title.toHtmlEscaped() + "</b>  <span style=\"color:" + grey() + ";\">" +
                                                     p.where.toHtmlEscaped() + "</span>",
                                  show, hide));
                chain = new LinkedRow;
                v->addWidget(chain);
                continue;
            }
            if (!chain) continue;
            const bool medium = pick.part == PactEditor::Part::Node && pick.index >= 6;
            const int size = pick.part == PactEditor::Part::Major ? 32 : medium ? 28 : 22;
            QWidget* c = chip(roundIcon(p.picture, px(size), QColor(22, 30, 52), p.off ? QColor(90, 92, 100) : QColor(200, 170, 90), dpr, 0.04),
                              size, {}, show, hide);
            if (p.off) c->setToolTip(tr("Deactivated"));
            chain->add(c);
        }
        if (chain) chain->finish();
    }
}
