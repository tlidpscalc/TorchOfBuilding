#include "VersionChanges.h"

#include "ConfigCatalog.h"
#include "ConfigPage.h"
#include "CraftDialog.h"
#include "Editors.h"
#include "GameImages.h"
#include "HeroEditor.h"
#include "HoverChip.h"
#include "Keywords.h"
#include "Lang.h"
#include "PactEditor.h"
#include "PrismDialog.h"
#include "SkillBoard.h"
#include "SkillCard.h"
#include "SlateEditor.h"
#include "Theme.h"
#include "UpgradeMoreCards.h"
#include "tob/Pactspirits.h"
#include "tob/Talents.h"
#include "tob/Versions.h"

#include <QCoreApplication>
#include <QGridLayout>
#include <QGraphicsOpacityEffect>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QScreen>
#include <QVBoxLayout>

#include <algorithm>
#include <map>
#include <optional>

namespace {

using Change = tob::VersionChange;
using Part = Change::Part;
using json = nlohmann::json;

constexpr long long kFilled = 1;                 // a tile's id: any but 0, which is an empty one
constexpr int kTileWide = 66, kTileHigh = 90;   // the Summary's gear tiles
const QColor kShared("#716b64");                // a card's affix that both items have

QString qs(const std::string& s) { return QString::fromStdString(s); }
QRect globalRect(const QWidget* w) { return {w->mapToGlobal(QPoint(0, 0)), w->size()}; }

QLabel* text(const QString& plain, const QColor& colour, bool bold = false) {
    auto* l = new QLabel(plain);
    l->setTextFormat(Qt::PlainText);   // names may be another player's
    if (plain.contains(QChar(0x2192))) {   // its arrow larger and gold; the rest stays as written
        l->setTextFormat(Qt::RichText);
        l->setText(plain.toHtmlEscaped().replace(QRegularExpression("\\s*\\x{2192}\\s*"), "&nbsp;" + VersionChanges::arrowHtml() + "&nbsp;"));
    }
    l->setStyleSheet("color: " + theme::css(colour) + (bold ? "; font-weight: bold;" : ";"));
    return l;
}

// The arrow from what was to what is: drawn, since the font's is thin and small (owner, 2027-01-01).
class Arrow : public QWidget {
public:
    Arrow(const QColor& colour, int wide) : colour_(colour) {
        setObjectName("versionArrow");
        setFixedSize(wide, wide * 3 / 4);
        setAttribute(Qt::WA_TransparentForMouseEvents);   // the pair under it has the cards
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const double w = width(), h = height(), middle = h / 2, neck = w * 0.52, shaft = h * 0.14;
        p.setPen(Qt::NoPen);
        p.setBrush(colour_);
        p.drawPolygon(QPolygonF({{1, middle - shaft}, {neck, middle - shaft}, {neck, 1}, {w - 1, middle}, {neck, h - 1}, {neck, middle + shaft}, {1, middle + shaft}}));
    }

private:
    QColor colour_;
};
constexpr int kArrow = 22, kSetupArrow = 36, kPageArrow = 56;   // between two pictures, two setups, two talent pages
constexpr int kSetupWide = 410;   // a skill with its supports, a Pactspirit with its chain

void fade(QWidget* w, double opacity) {
    auto* effect = new QGraphicsOpacityEffect(w);
    effect->setOpacity(opacity);
    w->setGraphicsEffect(effect);
}

// Widgets from left to right, in as many rows as the width needs.
class FlowLayout : public QLayout {
public:
    explicit FlowLayout(int across, int down) : across_(across), down_(down) { setContentsMargins(0, 0, 0, 0); }
    ~FlowLayout() override {
        while (QLayoutItem* item = takeAt(0)) delete item;
    }
    void addItem(QLayoutItem* item) override { items_.push_back(item); }
    int count() const override { return static_cast<int>(items_.size()); }
    QLayoutItem* itemAt(int i) const override { return i >= 0 && i < count() ? items_[static_cast<std::size_t>(i)] : nullptr; }
    QLayoutItem* takeAt(int i) override {
        QLayoutItem* item = itemAt(i);
        if (item) items_.erase(items_.begin() + i);
        return item;
    }
    Qt::Orientations expandingDirections() const override { return {}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return lay(QRect(0, 0, width, 0), false); }
    void setGeometry(const QRect& r) override {
        QLayout::setGeometry(r);
        lay(r, true);
    }
    QSize sizeHint() const override { return minimumSize(); }
    QSize minimumSize() const override {
        QSize size;
        for (const QLayoutItem* item : items_) size = size.expandedTo(item->sizeHint());
        return size;
    }

private:
    int lay(const QRect& r, bool place) const {
        int x = r.x(), y = r.y(), high = 0;
        for (QLayoutItem* item : items_) {
            const QSize size = item->sizeHint();
            if (x > r.x() && x + size.width() > r.x() + r.width()) {
                x = r.x();
                y += high + down_;
                high = 0;
            }
            if (place) item->setGeometry(QRect(QPoint(x, y), size));
            x += size.width() + across_;
            high = std::max(high, size.height());
        }
        return y + high - r.y();
    }
    int across_, down_;
    std::vector<QLayoutItem*> items_;
};

QLayout* flowIn(QVBoxLayout* box, int across = 18, int down = 10) {
    auto* holder = new QWidget;
    auto* flow = new FlowLayout(across, down);
    holder->setLayout(flow);
    QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    policy.setHeightForWidth(true);
    holder->setSizePolicy(policy);
    box->addWidget(holder);
    return flow;
}

// A pair of things and what the pointer on it shows.
class Pair : public QWidget {
public:
    std::function<void(QWidget*)> show;
    std::function<void()> hide;

protected:
    void enterEvent(QEnterEvent*) override {
        if (show) show(this);
    }
    void leaveEvent(QEvent*) override {
        if (hide) hide();
    }
};

// A talent page's picture (talentTree), telling which of its talents is pointed at.
class TreeView : public QLabel {
public:
    TreeView(const QPixmap& tree, int cols, int rows) : cols_(cols), rows_(rows) {
        setPixmap(tree);
        setFixedSize(tree.deviceIndependentSize().toSize());
        setMouseTracking(true);
    }
    std::function<void(tob::Cell, QRect)> show;
    std::function<void()> hide;

protected:
    void mouseMoveEvent(QMouseEvent* e) override {
        const int wide = width() / cols_, high = height() / rows_;
        const tob::Cell cell{static_cast<int>(e->position().x()) / wide, static_cast<int>(e->position().y()) / high};
        if (cell == last_) return;
        last_ = cell;
        show(cell, QRect(mapToGlobal(QPoint(cell.first * wide, cell.second * high)), QSize(wide, high)));
    }
    void leaveEvent(QEvent*) override {
        last_ = {-1, -1};
        hide();
    }

private:
    int cols_, rows_;
    tob::Cell last_{-1, -1};
};

const json* entryAt(const json& build, const char* list, int at) {
    const auto it = build.find(list);
    if (at < 0 || it == build.end() || !it->is_array() || at >= static_cast<int>(it->size()) || !(*it)[static_cast<std::size_t>(at)].is_object()) return nullptr;
    return &(*it)[static_cast<std::size_t>(at)];
}

const json& inside(const json& j, const char* key) {
    static const json none = json::object();
    const auto it = j.is_object() ? j.find(key) : j.end();
    return it == j.end() ? none : *it;
}

// The words that say what a memory's rarity looks like, as the item tiles and cards know them.
QString memoryRarity(const json& entry) {
    static const char* const kLooks[] = {"base", "magic", "rare", "epic", "ultimate"};
    const json& rarity = inside(inside(entry, "memory"), "rarity");
    const int r = rarity.is_number_integer() ? rarity.get<int>() : -1;
    return r >= 0 && r < 5 ? kLooks[r] : "custom";
}

void addRows(ItemCard& card, const QStringList& lines) {
    for (const QString& l : lines) {
        ItemCard::Row row;
        row.text = l;
        row.section = 1;
        card.rows.push_back(std::move(row));
    }
}

QStringList linesOf(const json& list) {
    QStringList out;
    if (list.is_array())
        for (const auto& l : list)
            if (l.is_string()) out << qs(l.get<std::string>());
            else if (l.is_object() && l.contains("text") && l["text"].is_string()) out << qs(l["text"].get<std::string>());
    return out;
}

// What both have, in grey on both.
void greyShared(ItemCard& a, ItemCard& b) {
    std::vector<bool> taken(b.rows.size());
    const auto grey = [](ItemCard::Row& row) {
        row.textColor = kShared;
        if (row.marker.isValid()) row.marker = kShared;
        row.ritual = false;   // its pot and blue name would stand out
    };
    for (ItemCard::Row& row : a.rows)
        for (std::size_t k = 0; k < b.rows.size(); ++k)
            if (!taken[k] && b.rows[k].text == row.text && b.rows[k].ritual == row.ritual) {
                taken[k] = true;
                grey(row);
                grey(b.rows[k]);
                break;
            }
}

// What a card of one side says over its name. The cards keep the game's dark look in every theme, so do these colours.
enum class Side { Before, After, Removed, Added, Moved };
CardBanner banner(Side side) {
    const theme::Tokens& t = theme::byId("game");
    switch (side) {
    case Side::Removed: return {VersionChanges::tr("Removed"), t.loss};
    case Side::Added: return {VersionChanges::tr("Added"), t.gain};
    case Side::Moved: return {VersionChanges::tr("Moved"), t.text};
    case Side::Before: return {VersionChanges::tr("Before"), t.muted};
    default: return {VersionChanges::tr("After"), t.gold};
    }
}

constexpr const char* kEmpty = "versionEmpty";   // a widget's property: nothing is there

QString levels(int before, int after) {
    if (before == after || after == 0) return {};
    return before > 0 ? VersionChanges::tr("Lv. %1").arg(QString::number(before) + QString::fromUtf8(" → ") + QString::number(after))
                      : VersionChanges::tr("Lv. %1").arg(after);
}

// A Config value as the Config tab says it.
QString configValue(const json& build, const std::string& name) {
    const json& config = inside(build, "config");
    const auto has = [&](const char* list) {
        const json& names = inside(config, list);
        return names.is_array() && std::ranges::find(names, json(name)) != names.end();
    };
    if (has("flags")) return VersionChanges::tr("On");
    if (has("flags_off")) return VersionChanges::tr("Off");
    for (const char* values : {"vars", "enemy"})
        if (const json& v = inside(inside(config, values), name.c_str()); v.is_number())
            return QString::number(v.get<double>(), 'g', 6) + (values[0] == 'v' && describeConfig(name, false).kind == ConfigKind::Percent ? "%" : "");
    return VersionChanges::tr("Default");
}

QString configName(const std::string& name) {
    if (const QString enemy = enemySettingLabel(name); !enemy.isEmpty()) return configLabelShown(name, enemy);
    return configLabelShown(name, describeConfig(name, false).label);
}

}  // namespace

VersionChanges::VersionChanges(const Sources& sources, QWidget* parent) : QWidget(parent), src_(sources) {
    setObjectName("versionChanges");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    for (int k = 0; k < 2; ++k) cards_.push_back(new ItemCardPopup(this));
    for (ItemCardPopup* card : cards_) card->hide();
}

void VersionChanges::hideEvent(QHideEvent* e) {
    hideCards();
    SkillCard::hideNow();
    QWidget::hideEvent(e);
}

void VersionChanges::hideCards() {
    for (ItemCardPopup* card : cards_) card->hide();
}

// Before's card on the left, after's on the right of it, beside the pair.
void VersionChanges::showCards(QWidget* at, const MakeCard& before, const MakeCard& after) {
    hideCards();
    if (!before && !after) return;
    const auto empty = [] {
        ItemCard card;
        card.translated = true;
        card.rarity = "custom";
        card.name = tr("Empty");
        return card;
    };
    ItemCard a = before ? before() : empty(), b = after ? after() : empty();
    if (before && after) greyShared(a, b);
    a.banner = banner(after ? Side::Before : Side::Removed);
    b.banner = banner(before ? Side::After : Side::Added);
    for (ItemCardPopup* card : cards_)
        if (src_.gear) card->setDetails(src_.gear->detailsView());
    const QRect place = globalRect(at);
    cards_[0]->showCard(a, place);
    cards_[1]->showCard(b, place.united(cards_[0]->geometry()));
    // No room on the right for both: both on the left, still in that order; no room there either: side by side where they fit.
    const int gap = 8, both = cards_[0]->width() + gap + cards_[1]->width();
    const QScreen* screen = at->screen();
    const QRect area = screen ? screen->availableGeometry() : QRect(0, 0, 1920, 1080);
    int x = place.right() + gap;
    if (x + both > area.right()) x = place.left() - gap - both;
    if (x < area.left()) x = std::max(area.left(), area.right() - both);
    if (!keywords::held(cards_[0]) && !keywords::held(cards_[1])) {
        cards_[0]->move(x, cards_[0]->y());
        cards_[1]->move(x + cards_[0]->width() + gap, cards_[1]->y());
    }
}

QVBoxLayout* VersionChanges::section(const QString& title) {
    const theme::Tokens& t = theme::current();
    auto* box = new QFrame;
    box->setObjectName("versionSection");
    box->setStyleSheet(QString("QFrame#versionSection { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %1, stop:1 %2);"
                               " border: 1px solid %3; border-radius: %4px; } QLabel { background: transparent; }")
                           .arg(theme::css(t.panelTop), theme::css(t.base), theme::css(t.gold, 170))
                           .arg(theme::radius()));
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(12, 8, 12, 12);
    v->setSpacing(8);
    QLabel* name = text(title, t.heading, true);
    QFont f = name->font();
    f.setPointSizeF(f.pointSizeF() * 1.15);
    name->setFont(f);
    v->addWidget(name);
    column_->addWidget(box);
    said_ << title;
    return v;
}

QString VersionChanges::arrowHtml() {
    return "<span style='color: " + theme::current().gold.name() + "; font-size: x-large; font-weight: bold;'>&rarr;</span>";
}

// before -> after with a caption over them, and both cards for the pointer on it.
QWidget* VersionChanges::pair(QWidget* before, QWidget* after, const QString& caption, MakeCard beforeCard, MakeCard afterCard) {
    auto* box = new Pair;
    box->setObjectName("versionPair");
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(3);
    const theme::Tokens& t = theme::current();
    const bool removed = before && after->property(kEmpty).toBool(), added = before && before->property(kEmpty).toBool();
    const QColor colour = removed ? t.loss : added ? t.gain : t.muted;
    if (!caption.isEmpty()) {
        QLabel* l = text(removed ? tr("%1: removed").arg(caption) : added ? tr("%1: added").arg(caption) : caption, colour);
        l->setAlignment(Qt::AlignCenter);
        v->addWidget(l);
    }
    auto* row = new QHBoxLayout;
    row->setSpacing(4);
    if (before) {   // none: the same thing, changed inside
        if (removed) fade(before, 0.5);
        row->addWidget(before, 0, Qt::AlignVCenter);
        row->addWidget(new Arrow(removed || added ? colour : t.gold, kArrow), 0, Qt::AlignVCenter);
    }
    row->addWidget(after, 0, Qt::AlignVCenter);
    v->addLayout(row);
    if (beforeCard || afterCard) {
        box->show = [this, beforeCard, afterCard](QWidget* at) { showCards(at, beforeCard, afterCard); };
        box->hide = [this] { hideCards(); };
    }
    return box;
}

QWidget* VersionChanges::round(const QPixmap& picture, int size, bool gold, const QString& name, std::function<void(QWidget*)> show, QColor ring) {
    const qreal dpr = devicePixelRatioF();
    if (!ring.isValid()) ring = gold ? QColor(214, 162, 30) : QColor(120, 132, 156);
    QPixmap shown = name.isEmpty() ? emptySlot(size, dpr, false) : roundIcon(picture, size, QColor(28, 34, 48), ring, dpr);
    if (picture.isNull() && !name.isEmpty()) {   // none was published: the name's first letters stand in
        QString initials;
        for (const QString& word : name.split(QRegularExpression("[\\s:]+"), Qt::SkipEmptyParts))
            if (initials.size() < 2 && word[0].isLetter()) initials += word[0].toUpper();
        QPainter p(&shown);
        QFont f = p.font();
        f.setBold(true);
        f.setPixelSize(size / 3);
        p.setFont(f);
        p.setPen(QColor("#d8d2c8"));
        p.drawText(QRectF(0, 0, size, size), Qt::AlignCenter, initials);
    }
    auto* chip = new HoverChip(shown, size, {});
    chip->setProperty(kEmpty, name.isEmpty());
    if (!show) chip->setObjectName("summaryPicture");
    else chip->hide = [] { SkillCard::hideCard(); };
    chip->show = std::move(show);
    return chip;
}

QWidget* VersionChanges::skillChip(const json* entry, const std::string& name, bool support, const CardBanner& side) {
    if (name.empty()) return round({}, support ? 30 : 42, false, {});
    const auto card = src_.skillData->find(name);
    const json shown = entry && entry->is_object() ? *entry : json{{"name", name}};
    QPixmap picture = followerSkillImage(name);   // a Tartarus skill's own
    if (picture.isNull()) picture = skillIcon(card == src_.skillData->end() ? nullptr : &*card, qs(name));
    return round(picture, support ? 30 : 42, !support, lang::skill(qs(name)),
                 [this, shown, support, side](QWidget* w) { src_.skills->showEntryCard(shown, support, globalRect(w), w->screen(), side); });
}

QWidget* VersionChanges::skillPair(const json* before, const json* after, const std::string& was, const std::string& now, bool support) {
    return pair(skillChip(before, was, support, banner(now.empty() ? Side::Removed : Side::Before)),
                skillChip(after, now, support, banner(was.empty() ? Side::Added : Side::After)), {});
}

const json* VersionChanges::boardOf(const std::string& slug) const {
    for (const auto& b : *src_.boards)
        if (b.value("slug", "") == slug) return &b;
    return nullptr;
}

// The hover card of an item, memory, slate or prism of a build, in the app's language.
VersionChanges::MakeCard VersionChanges::cardOf(const json* entry, const Change& change) const {
    if (!entry) return {};
    switch (change.part) {
    case Part::Gear: return [this, item = *entry] { return inLanguage(src_.gear->cardForItem(item)); };
    case Part::Slate: return [this, slate = *entry] { return src_.slates->cardFor(slate); };
    case Part::Prism:
        return [this, prism = *entry, inverse = change.where == "inverse"] { return inverse ? inverseItemCard(prism) : prismItemCard(prism, src_.craft->prisms); };
    case Part::Memory:
        return [this, memory = *entry, slot = entry == entryAt(after_, "hero_memories", change.atAfter) ? change.atAfter : change.atBefore,
                after = entry == entryAt(after_, "hero_memories", change.atAfter)] {
            ItemCard card;
            card.translated = true;
            card.rarity = memoryRarity(memory);
            card.name = lang::name(qs(memory.value("name", "")));
            card.picture = memoryImage(memory.value("name", ""));
            if (const json& level = inside(inside(memory, "memory"), "level"); level.is_number()) card.typeLine = tr("Lv. %1").arg(level.get<int>());
            src_.hero->memoryRows(after ? after_ : before_, memory, slot, card);
            return card;
        };
    default: return {};
    }
}

// A gear slot, memory, slate or prism as its tab's tile, or the empty box where there is none.
QWidget* VersionChanges::itemTile(const json* entry, const Change& change, const QString& slot) {
    auto* tile = new ItemTile;
    tile->setObjectName("versionTile");
    tile->setFixedSize(kTileWide, kTileHigh);
    tile->setDraggable(false);
    tile->setAcceptsDrops(false);
    if (!entry) {
        tile->setEmpty(slot);
        tile->setProperty(kEmpty, true);
        return tile;
    }
    const QString name = lang::name(qs(entry->value("name", "")));
    switch (change.part) {
    case Part::Gear: src_.gear->fillItemTile(tile, *entry); break;
    case Part::Slate: src_.slates->fillTile(tile, kFilled, *entry); break;
    case Part::Prism: tile->setItem(kFilled, "epic", change.where == "inverse" ? prismImage("Inverse Image") : prismPicture(*entry), name); break;
    default: tile->setItem(kFilled, memoryRarity(*entry), memoryImage(entry->value("name", "")), name); break;
    }
    return tile;
}

void VersionChanges::say(const Change& change) {
    said_ << QString("%1 -> %2").arg(qs(change.before.empty() ? "(none)" : change.before), qs(change.after.empty() ? "(none)" : change.after));
    for (const auto& l : change.removed) said_ << "- " + qs(l);
    for (const auto& l : change.added) said_ << "+ " + qs(l);
    for (const auto& p : change.picks) said_ << QString("  %1 -> %2").arg(qs(p.before.empty() ? "(none)" : p.before), qs(p.after.empty() ? "(none)" : p.after));
}

void VersionChanges::addItems(const std::vector<Change>& changes) {
    QLayout* flow = nullptr;
    for (const Change& c : changes) {
        if (c.part != Part::Gear) continue;
        if (!flow) flow = flowIn(section(tr("Gear")));
        const QString slot = QCoreApplication::translate("GearEditor", c.where.c_str());
        const json *was = entryAt(before_, "items", c.atBefore), *now = entryAt(after_, "items", c.atAfter);
        flow->addWidget(pair(itemTile(was, c, slot), itemTile(now, c, slot), slot, cardOf(was, c), cardOf(now, c)));
        say(c);
    }
}

void VersionChanges::addHero(const std::vector<Change>& changes) {
    QVBoxLayout* v = nullptr;
    QLayout *traits = nullptr, *memories = nullptr;
    const auto body = [&] { return v ? v : v = section(tr("Hero")); };
    const auto treeOf = [](const json& build) {
        const json& tree = inside(inside(build, "traits"), "tree");
        return tree.is_string() ? tree.get<std::string>() : std::string();
    };
    const auto traitCard = [this](const std::string& tree, const std::string& name, int level) -> MakeCard {
        if (name.empty()) return {};
        return [this, tree, name, level] {
            ItemCard card;
            card.translated = true;
            card.rarity = "rare";
            card.name = lang::name(qs(name));
            card.typeLine = tr("Lv. %1").arg(std::max(level, 1));
            card.picture = heroTraitImage(tree, name);
            addRows(card, src_.hero->traitLines(tree, name, level));
            return card;
        };
    };
    for (const Change& c : changes) {
        if (c.part == Part::Level) {
            body()->addWidget(text(tr("Level %1").arg(QString("%1 → %2").arg(c.countBefore).arg(c.countAfter)), theme::current().textStrong));
            said_ << QString("level %1 -> %2").arg(c.countBefore).arg(c.countAfter);
        } else if (c.part == Part::Hero || c.part == Part::Trait) {
            if (!traits) traits = flowIn(body());
            const bool tree = c.part == Part::Hero;
            const auto chip = [&](const json& build, const std::string& name) {
                return round(tree ? heroImage(name) : heroTraitImage(treeOf(build), name), 42, true, tree ? src_.hero->treeTitle(name) : lang::name(qs(name)));
            };
            const QString caption = tree ? src_.hero->treeTitle(c.after) : c.before.empty() ? lang::name(qs(c.after)) : c.before == c.after || c.after.empty() ? levels(c.countBefore, c.countAfter) : QString();
            traits->addWidget(pair(c.before == c.after ? nullptr : chip(before_, c.before), chip(after_, c.after), caption,
                                   tree ? MakeCard{} : traitCard(treeOf(before_), c.before, c.countBefore), tree ? MakeCard{} : traitCard(treeOf(after_), c.after, c.countAfter)));
            say(c);
        } else if (c.part == Part::Memory) {
            if (!memories) memories = flowIn(body());
            const QString slot = QCoreApplication::translate("HeroEditor", c.where.c_str());
            const json *was = entryAt(before_, "hero_memories", c.atBefore), *now = entryAt(after_, "hero_memories", c.atAfter);
            memories->addWidget(pair(itemTile(was, c, slot), itemTile(now, c, slot), slot, cardOf(was, c), cardOf(now, c)));
            say(c);
        }
    }
}

// A follower skill's mods have names and no pictures: each a tag with its own card.
QWidget* VersionChanges::modPair(const Change& skill, const Change::Pick& p) {
    const theme::Tokens& t = theme::current();
    const auto tag = [&](const std::string& name) {
        QLabel* l = text(name.empty() ? tr("Empty") : lang::name(qs(name)), name.empty() ? t.muted : t.text);
        l->setStyleSheet(l->styleSheet() + QString(" border: 1px %1 %2; border-radius: %3px; padding: 3px 7px;")
                                               .arg(name.empty() ? "dashed" : "solid", theme::css(t.border)).arg(theme::radiusSmall()));
        l->setProperty(kEmpty, name.empty());
        return l;
    };
    const auto card = [this](const std::string& skillName, const std::string& name, int at) -> MakeCard {
        if (name.empty()) return {};
        return [this, skillName, name, tempered = at >= Change::kApart] {
            ItemCard card;
            card.translated = true;
            card.rarity = tempered ? "rare" : "magic";
            card.name = lang::name(qs(name));
            card.typeLine = lang::skill(qs(skillName)) + (tempered ? QString::fromUtf8("  ·  ") + tr("Tempered") : QString());
            const json& pool = inside(inside(inside(src_.craft->followers, "mods"), skillName.c_str()), tempered ? "temper" : "drop");
            for (const auto& mod : pool)
                if (mod.is_object() && mod.value("name", "") == name)
                    for (const QString& l : linesOf(inside(mod, "lines"))) addRows(card, {lang::text(l)});
            return card;
        };
    };
    return pair(tag(p.before), tag(p.after), {}, card(skill.before, p.before, p.atBefore), card(skill.after, p.after, p.atAfter));
}

// Each skill that changed, and behind it the supports that did.
QWidget* VersionChanges::swapped(QWidget* before, QWidget* after) {
    const theme::Tokens& t = theme::current();
    auto* box = new QWidget;
    box->setObjectName("versionSetups");
    auto* row = new QHBoxLayout(box);
    row->setContentsMargins(0, 0, 0, 4);
    row->setSpacing(12);
    const auto side = [&](QWidget* w) {
        if (!w) w = setup(round({}, 42, false, {}), {}, {}, {});
        w->setFixedWidth(kSetupWide);
        row->addWidget(w, 0, Qt::AlignTop);
    };
    const QColor colour = !after ? t.loss : !before ? t.gain : t.gold;
    if (before && !after) fade(before, 0.6);
    side(before);
    auto* middle = new QVBoxLayout;   // the arrow level with the two names
    middle->addSpacing(10);
    middle->addWidget(new Arrow(colour, kSetupArrow), 0, Qt::AlignHCenter);
    if (!before || !after) middle->addWidget(text(after ? tr("Added") : tr("Removed"), colour, true), 0, Qt::AlignHCenter);
    middle->addStretch(1);
    row->addLayout(middle);
    side(after);
    row->addStretch(1);
    return box;
}

QWidget* VersionChanges::setup(QWidget* picture, const QString& name, const QString& note, const std::vector<QWidget*>& under) {
    const theme::Tokens& t = theme::current();
    auto* box = new QWidget;
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(4);
    auto* head = new QHBoxLayout;
    head->setSpacing(8);
    head->addWidget(picture);
    auto* about = new QVBoxLayout;
    about->setSpacing(1);
    about->addStretch(1);
    about->addWidget(name.isEmpty() ? text(tr("Empty"), t.muted) : text(name, t.textStrong, true));
    if (!note.isEmpty()) about->addWidget(text(note, t.muted));
    about->addStretch(1);
    head->addLayout(about, 1);
    v->addLayout(head);
    for (QWidget* w : under) v->addWidget(w);
    return box;
}

QWidget* VersionChanges::skillSetup(const json* entry, const std::string& name, int level, const CardBanner& side) {
    if (name.empty()) return nullptr;
    std::vector<QWidget*> under;
    const json& supports = entry ? inside(*entry, "supports") : inside({}, "");
    std::vector<std::pair<const json*, std::string>> filled;   // the empty slots after the last support say nothing
    if (supports.is_array())
        for (const json& s : supports)
            filled.emplace_back(s.is_object() ? &s : nullptr, s.is_string() ? s.get<std::string>() : inside(s, "name").is_string() ? s["name"].get<std::string>() : std::string());
    while (!filled.empty() && filled.back().second.empty()) filled.pop_back();
    if (!filled.empty()) {
        auto* row = new LinkedRow;
        for (const auto& [at, support] : filled) row->add(skillChip(at, support, true, side));
        row->finish();
        under.push_back(row);
    }
    return setup(skillChip(entry, name, false, side), lang::skill(qs(name)), level > 0 ? tr("Lv. %1").arg(level) : QString(), under);
}

// One support for another of the same skill, both named beside them: two small pictures alone said too little (owner, 2027-01-01).
QWidget* VersionChanges::supportChange(const json* before, const json* after, const std::string& was, const std::string& now) {
    const theme::Tokens& t = theme::current();
    auto* box = new QWidget;
    auto* row = new QHBoxLayout(box);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(8);
    row->addWidget(skillPair(before, after, was, now, true));
    auto* names = new QVBoxLayout;
    names->setSpacing(0);
    names->addStretch(1);
    if (was == now) {
        names->addWidget(text(lang::skill(qs(now)), t.textStrong));
        names->addWidget(text(tr("other settings"), t.muted));
    } else {
        names->addWidget(was.empty() ? text(tr("Added"), t.gain) : text(lang::skill(qs(was)), t.muted));
        names->addWidget(now.empty() ? text(tr("Removed"), t.loss) : text(lang::skill(qs(now)), t.textStrong));
    }
    names->addStretch(1);
    row->addLayout(names, 1);
    box->setFixedWidth(265);
    return box;
}

void VersionChanges::addSkills(const std::vector<Change>& changes, bool follower) {
    QVBoxLayout* v = nullptr;
    const auto body = [&] { return v ? v : v = section(follower ? tr("Follower") : tr("Skills")); };
    const auto entry = [&](const json& build, const Change& c, int at) -> const json* {
        if (at < 0) return nullptr;
        if (c.part != Part::FollowerSkill) return entryAt(inside(build, "skills"), c.part == Part::ActiveSkill ? "active" : "passive", at);
        return at == 0 ? &inside(inside(build, "follower"), "innate") : entryAt(inside(build, "follower"), "skills", at - 1);
    };
    for (const Change& c : changes) {
        const bool skill = follower ? c.part == Part::FollowerSkill : c.part == Part::ActiveSkill || c.part == Part::PassiveSkill;
        if (follower && c.part == Part::Follower) {
            const auto name = [](const std::string& n) { return n.empty() ? tr("No follower") : lang::name(qs(n)); };
            body()->addWidget(text(name(c.before) + QString::fromUtf8("  →  ") + name(c.after), theme::current().textStrong, true));
            say(c);
        } else if (!follower && c.part == Part::MainSkill) {
            const auto name = [](const std::string& n) { return n.empty() ? tr("None") : lang::skill(qs(n)); };
            body()->addWidget(text(tr("Main skill: %1").arg(name(c.before) + QString::fromUtf8("  →  ") + name(c.after)), theme::current().textStrong));
            said_ << "Main skill";
            say(c);
        }
        if (!skill) continue;
        const json *was = entry(before_, c, c.atBefore), *now = entry(after_, c, c.atAfter);
        if (!follower && c.before != c.after) {   // another skill brings its own supports: whole against whole
            body()->addWidget(swapped(skillSetup(was, c.before, c.countBefore, banner(c.after.empty() ? Side::Removed : Side::Before)),
                                      skillSetup(now, c.after, c.countAfter, banner(c.before.empty() ? Side::Added : Side::After))));
            say(c);
            continue;
        }
        auto* line = new QHBoxLayout;
        line->setSpacing(14);
        // The same skill once, another as a pair.
        QWidget* picture = c.before == c.after ? skillChip(now, c.after, false, {}) : skillPair(was, now, c.before, c.after, false);
        auto* about = new QVBoxLayout;
        about->setSpacing(1);
        about->addStretch(1);
        if (c.before != c.after && !c.before.empty()) about->addWidget(text(lang::skill(qs(c.before)), theme::current().muted));
        if (!c.after.empty()) about->addWidget(text(lang::skill(qs(c.after)), theme::current().textStrong, true));
        if (c.before.empty() || c.after.empty()) about->addWidget(text(c.after.empty() ? tr("Removed") : tr("Added"), c.after.empty() ? theme::current().loss : theme::current().gain));
        QStringList notes;
        if (const QString level = levels(c.countBefore, c.countAfter); !level.isEmpty() && c.before == c.after) notes << level;
        if (c.settings) notes << tr("other settings");
        if (!notes.isEmpty()) about->addWidget(text(notes.join(QString::fromUtf8("  ·  ")), theme::current().muted));
        about->addStretch(1);
        auto* left = new QWidget;
        auto* both = new QHBoxLayout(left);
        both->setContentsMargins(0, 0, 0, 0);
        both->setSpacing(8);
        both->addWidget(picture);
        both->addLayout(about, 1);
        left->setFixedWidth(300);
        line->addWidget(left, 0, Qt::AlignTop);
        auto* rest = new QVBoxLayout;
        line->addLayout(rest, 1);
        QLayout* picks = nullptr;
        for (const auto& p : c.picks) {
            if (!picks) picks = flowIn(rest, 12, 6);
            if (follower) {
                picks->addWidget(modPair(c, p));
                continue;
            }
            const auto of = [](const json* skill, int at) { return skill ? entryAt(*skill, "supports", at) : nullptr; };
            picks->addWidget(supportChange(of(was, p.atBefore), of(now, p.atAfter), p.before, p.after));
        }
        body()->addLayout(line);
        say(c);
    }
}

// Both boards side by side, as the talent pages: a slate has no slot, so only its place on the board tells which is which
// (owner, 2027-01-01). What was taken off, put on, changed or moved is outlined, the rest dimmed.
void VersionChanges::addSlates(const std::vector<Change>& changes) {
    struct Mark {
        Side side = Side::Before;
        const json *was = nullptr, *now = nullptr;   // in before_ and after_, which outlive the pictures
    };
    std::map<int, Mark> marks[2];   // by the slate's place in each build
    std::map<Side, int> counts;
    for (const Change& c : changes) {
        if (c.part == Part::SlatesMoved) {
            for (const auto& p : c.picks) {
                const Mark m{Side::Moved, entryAt(before_, "slates", p.atBefore), entryAt(after_, "slates", p.atAfter)};
                marks[0][p.atBefore] = marks[1][p.atAfter] = m;
            }
            counts[Side::Moved] = c.countAfter;
            said_ << QString("moved %1").arg(c.countAfter);
        } else if (c.part == Part::Slate) {
            const Side side = c.atAfter < 0 ? Side::Removed : c.atBefore < 0 ? Side::Added : Side::After;
            const Mark m{side, entryAt(before_, "slates", c.atBefore), entryAt(after_, "slates", c.atAfter)};
            if (c.atBefore >= 0) marks[0][c.atBefore] = m;
            if (c.atAfter >= 0) marks[1][c.atAfter] = m;
            ++counts[side];
            say(c);
        }
    }
    if (counts.empty()) return;
    QVBoxLayout* v = section(tr("Slates"));
    const theme::Tokens& t = theme::current();
    auto* legend = new QHBoxLayout;
    legend->setSpacing(18);
    const auto entry = [&](Side side, const QString& words, const QColor& colour) {
        if (counts.contains(side)) legend->addWidget(text(words.arg(counts[side]), colour, true));
    };
    entry(Side::Removed, tr("Removed: %1"), t.loss);
    entry(Side::Added, tr("Added: %1"), t.gain);
    entry(Side::After, tr("Changed: %1"), t.gold);
    entry(Side::Moved, tr("Moved: %1"), t.textStrong);
    legend->addStretch(1);
    v->addLayout(legend);

    constexpr int kCell = 42, kSize = 6;
    if (!slateDrawer_) {
        slateDrawer_ = new SlateEditor(src_.slates->slateData(), this);
        slateDrawer_->hide();
    }
    auto* boards = new QWidget;
    auto* row = new QHBoxLayout(boards);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(10);
    const theme::Tokens& game = theme::byId("game");   // the board keeps the game's colours
    const std::map<Side, QColor> line{{Side::Removed, game.loss}, {Side::Added, game.gain}, {Side::After, game.gold}, {Side::Moved, game.textStrong}};
    for (const int k : {0, 1}) {
        json shown = {{"slates", inside(k ? after_ : before_, "slates")}};
        if (!shown["slates"].is_array()) shown["slates"] = json::array();
        slateDrawer_->setBuild(nullptr);
        drawn_ = std::move(shown);
        slateDrawer_->setBuild(&drawn_);
        QPixmap board = slateDrawer_->boardPicture(kCell);
        std::map<tob::Cell, int> at;
        std::map<int, QPainterPath> shapes;
        for (int r = 0; r < kSize; ++r)
            for (int c = 0; c < kSize; ++c)
                if (const int i = slateDrawer_->slateAtCell(c, r); i >= 0) {
                    at[{c, r}] = i;
                    QPainterPath cell;
                    cell.addRect(c * kCell, r * kCell, kCell, kCell);
                    shapes[i] = shapes[i].united(cell);
                }
        {
            QPainter p(&board);
            p.setRenderHint(QPainter::Antialiasing);
            for (const auto& [i, shape] : shapes)
                if (!marks[k].contains(i)) p.fillPath(shape, QColor(14, 18, 26, 165));
            for (const auto& [i, shape] : shapes) {
                const auto m = marks[k].find(i);
                if (m == marks[k].end()) continue;
                p.setClipPath(shape);   // the line stays inside its slate, clear of the next one's
                p.strokePath(shape.simplified(), QPen(QColor(8, 10, 16), 13, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));   // told from a slate of its colour
                p.strokePath(shape.simplified(), QPen(line.at(m->second.side), 7, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
            }
        }
        auto* view = new TreeView(board, kSize, kSize);
        view->setObjectName("versionSlates");
        for (const auto& [cell, i] : at)
            if (marks[k].contains(i) && marks[k][i].side != Side::Moved) {
                view->setProperty("hoverPoint", QPoint(cell.first * kCell + kCell / 2, cell.second * kCell + kCell / 2));   // the window check's
                break;
            }
        view->hide = [this] { hideCards(); };
        view->show = [this, k, at, boards, mine = marks[k]](tob::Cell cell, QRect) {
            const auto i = at.find(cell);
            if (i == at.end()) return hideCards();
            const auto m = mine.find(i->second);
            if (m != mine.end() && m->second.side != Side::Moved) {
                const Change slate{.part = Part::Slate};
                return showCards(boards, cardOf(m->second.was, slate), cardOf(m->second.now, slate));
            }
            hideCards();
            const json* slate = entryAt(k ? after_ : before_, "slates", i->second);
            if (!slate) return;
            ItemCard card = src_.slates->cardFor(*slate);
            if (m != mine.end()) card.banner = banner(Side::Moved);
            cards_[0]->showCard(card, globalRect(boards));
        };
        if (k) row->addWidget(new Arrow(t.gold, kPageArrow), 0, Qt::AlignVCenter);
        row->addWidget(view);
    }
    v->addWidget(boards, 0, Qt::AlignLeft);
}

// A page's board and points, its core talents, and its tree: one with the points gained and lost ringed, or both when it is
// another board.
QWidget* VersionChanges::talentPage(const Change& c) {
    const theme::Tokens& t = theme::current();
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);
    const auto boardName = [](const std::string& slug) { return slug.empty() ? tr("No page") : lang::name(qs(slug).replace('_', ' ')); };
    auto* head = new QHBoxLayout;
    head->setSpacing(6);
    const bool same = c.before == c.after;
    if (!same) {
        head->addWidget(round(boardImage(c.before), 34, true, c.before.empty() ? QString() : boardName(c.before)));
        head->addWidget(text(boardName(c.before), t.muted));
        head->addWidget(new Arrow(t.gold, kArrow));
    }
    head->addWidget(round(boardImage(c.after), 34, true, c.after.empty() ? QString() : boardName(c.after)));
    head->addWidget(text(boardName(c.after), t.textStrong, true));
    const QString points = c.countBefore == c.countAfter ? QString::number(c.countAfter) : QString::fromUtf8("%1 → %2").arg(c.countBefore).arg(c.countAfter);
    head->addWidget(text(tr("points: %1").arg(points), t.muted));
    head->addSpacing(10);
    const auto core = [&](const std::string& slug, const std::string& name) -> MakeCard {
        const json* board = name.empty() ? nullptr : boardOf(slug);
        if (!board) return {};
        return [board, slug, name] {
            ItemCard card;
            card.translated = true;
            card.rarity = "legendary";
            card.name = lang::name(qs(name));
            card.picture = coreTalentImage(slug, name);
            for (const auto& option : board->value("core_talents", json::array()))
                if (option.value("name", "") == name) {
                    QStringList lines;
                    for (const QString& l : linesOf(inside(option, "mods"))) lines << lang::line(l);
                    addRows(card, lines);
                }
            return card;
        };
    };
    const auto coreChip = [&](const std::string& slug, const std::string& name) {
        return round(name.empty() ? QPixmap() : coreTalentImage(slug, name), 34, true, name.empty() ? QString() : lang::name(qs(name)));
    };
    for (const auto& p : c.picks)
        head->addWidget(pair(coreChip(c.before, p.before), coreChip(c.after, p.after), {}, core(c.before, p.before), core(c.after, p.after)));
    head->addStretch(1);
    v->addLayout(head);
    const json *was = entryAt(before_, "talents", c.atBefore), *now = entryAt(after_, "talents", c.atAfter);
    if (same && !c.settings) return page;   // only its core talents
    auto* trees = new QHBoxLayout;
    trees->setSpacing(10);
    const auto tree = [&](const json* panel, const json* old, const std::string& slug) {
        const json* board = panel ? boardOf(slug) : nullptr;
        if (!board) return;
        auto* view = new TreeView(talentTree(*panel, old, *board, devicePixelRatioF()), tob::kTalentCols, tob::kTalentRows);
        view->setObjectName("versionTree");
        const auto at = [](const json* p, tob::Cell cell) {
            int n = 0;
            if (p)
                for (const auto& node : inside(*p, "nodes"))
                    if (node.is_array() && node.size() > 2 && node[0] == cell.first && node[1] == cell.second) n += node[2].get<int>();
            return n;
        };
        view->hide = [this] { hideCards(); };
        view->show = [this, view, board, slug, at, panel = *panel, before = old ? *old : json(), compared = old != nullptr](tob::Cell cell, QRect) {
            hideCards();
            const auto source = tob::inverseSource(panel, cell).value_or(cell);
            const auto node = std::ranges::find_if((*board)["nodes"], [&](const auto& n) { return n["col"] == source.first && n["row"] == source.second; });
            if (node == (*board)["nodes"].end() || tob::prismSlot(panel) == cell || tob::inverseSlot(panel) == cell) return;
            ItemCard card;
            card.translated = true;
            card.rarity = "base";
            card.name = lang::name(qs(node->value("name", "")));
            card.picture = talentImage(slug, source.first, source.second);
            const int now = at(&panel, cell), had = compared ? at(&before, cell) : now;
            card.typeLine = tr("points: %1").arg(now == had ? QString::number(now) : QString::fromUtf8("%1 → %2").arg(had).arg(now));
            QStringList lines;
            for (const QString& l : linesOf(inside(*node, "mods"))) lines << lang::line(l);
            addRows(card, lines);
            cards_[0]->showCard(card, globalRect(view));
        };
        trees->addWidget(view);
    };
    if (!same) {
        tree(was, nullptr, c.before);
        if (was && now) trees->addWidget(new Arrow(t.gold, kPageArrow), 0, Qt::AlignVCenter);
    }
    tree(now, same ? was : nullptr, c.after);
    trees->addStretch(1);
    v->addLayout(trees);
    return page;
}

void VersionChanges::addTalents(const std::vector<Change>& changes) {
    QVBoxLayout* v = nullptr;
    QLayout *pages = nullptr, *prisms = nullptr;
    const auto body = [&] { return v ? v : v = section(tr("Talents")); };
    for (const Change& c : changes)
        if (c.part == Part::Talents) {
            if (!pages) pages = flowIn(body(), 24, 14);
            pages->addWidget(talentPage(c));
            say(c);
        }
    if (pages) v->addWidget(text(tr("Green: more points, red: fewer points"), theme::current().muted));
    for (const Change& c : changes) {
        if (c.part != Part::Prism) continue;
        if (!prisms) prisms = flowIn(body());
        const auto installed = [&](const json& build, int at) -> const json* {
            const json* page = entryAt(build, "talents", at);
            return page && inside(*page, c.where.c_str()).is_object() && page->contains(c.where) ? &(*page)[c.where] : nullptr;
        };
        const json *was = installed(before_, c.atBefore), *now = installed(after_, c.atAfter);
        prisms->addWidget(pair(itemTile(was, c, tr("Empty")), itemTile(now, c, tr("Empty")), tr("Page %1").arg(std::max(c.atBefore, c.atAfter) + 1), cardOf(was, c), cardOf(now, c)));
        say(c);
    }
}

// Each Pactspirit that changed, and behind it the Fates that did.
namespace {

// A Pactspirit's nodes as its chain runs (Micro, Micro, Medium three times), and what a place on it is called.
QString pactPlace(int at, const json* pact) {
    if (at >= Change::kApart) {
        int medium = 0;
        if (const json& variant = pact ? inside(inside(*pact, "undetermined"), "variant") : inside({}, ""); variant.is_string())
            for (const auto& known : tob::pact::kVariants)
                if (variant == known.name) medium = known.medium;
        return QCoreApplication::translate("PactEditor", "Extra %1 Fate slot").arg(QCoreApplication::translate("PactEditor", at - Change::kApart < medium ? "Medium" : "Micro"));
    }
    return at >= 6 ? QCoreApplication::translate("PactEditor", "Medium %1").arg(at - 5) : QCoreApplication::translate("PactEditor", "Micro %1").arg(at + 1);
}

const json* fateAt(const json* pact, int at) {
    if (!pact || at < 0) return nullptr;
    if (at >= Change::kApart) return entryAt(inside(*pact, "undetermined"), "slots", at - Change::kApart);
    const json& fate = inside(inside(*pact, "fates"), std::to_string(at).c_str());
    return fate.contains("name") ? &fate : nullptr;
}

} // namespace

// A Pactspirit with its whole chain, each Fate in its place: what differs from `other` is ringed (owner, 2027-01-01: which slot
// a Fate was swapped in has to show). On the same Pactspirit the nodes that stayed are dimmed.
QWidget* VersionChanges::pactSetup(const json* pact, const json* other, const Change& c, bool after) {
    const std::string& name = after ? c.after : c.before;
    if (!pact || name.empty()) return nullptr;
    const theme::Tokens& game = theme::byId("game");
    const auto pactCard = [this](const json* of) -> MakeCard {
        if (!of) return {};
        return [pact = *of] {
            ItemCard card;
            card.translated = true;
            card.rarity = "rare";
            card.name = lang::name(qs(pact.value("name", "")));
            card.picture = pactspiritImage(pact.value("name", ""));
            if (const json& level = inside(pact, "level"); level.is_number()) card.typeLine = tr("Lv. %1").arg(level.get<int>());
            addRows(card, PactEditor::shown(PactEditor::summed(linesOf(inside(pact, "lines")))));
            return card;
        };
    };
    struct Place {
        QString name;
        QPixmap picture;
        QStringList lines;
    };
    // What is in a place: its Fate, else the node's own effect.
    const auto placeOf = [this](const json* of, int at) -> std::optional<Place> {
        if (!of) return {};
        if (const json* fate = fateAt(of, at))
            return Place{qs(fate->value("name", "")), fateImage(fate->value("name", "")), PactEditor::linesOfFate(src_.craft->fates, *fate)};
        const auto known = src_.craft->pactspirits.find(of->value("name", ""));
        if (at >= Change::kApart || known == src_.craft->pactspirits.end()) return {};
        const auto nodes = tob::pact::branchNodes(*known);
        if (at >= static_cast<int>(nodes.size())) return {};
        const json& node = *nodes[static_cast<std::size_t>(at)];
        return Place{qs(node.value("name", "")), pactNodeImage(of->value("name", ""), node.value("order", at + 1)), linesOf(inside(node, "lines"))};
    };
    const auto placeCard = [placeOf](const json* of, int at) -> MakeCard {
        const auto place = placeOf(of, at);
        if (!place) return {};
        return [place = *place, where = pactPlace(at, of)] {
            ItemCard card;
            card.translated = true;
            card.rarity = "magic";
            card.name = lang::name(place.name);
            card.typeLine = where;
            card.picture = place.picture;
            addRows(card, PactEditor::shown(place.lines));
            return card;
        };
    };
    const bool same = c.before == c.after;
    const json *was = after ? other : pact, *now = after ? pact : other;
    const auto chip = [&](const QPixmap& picture, int size, const QString& title, const QColor& ring, MakeCard a, MakeCard b) {
        QWidget* w = round(picture, size, true, title, [this, a, b](QWidget* at) { showCards(at, a, b); }, ring);
        static_cast<HoverChip*>(w)->hide = [this] { hideCards(); };
        return w;
    };
    std::map<int, QColor> changed;
    for (const auto& p : c.picks) changed[std::max(p.atBefore, p.atAfter)] = p.before.empty() ? game.gain : p.after.empty() ? game.loss : game.gold;
    const auto node = [&](int at, int size) {
        const auto place = placeOf(pact, at);
        const bool differs = changed.contains(at) && was && now;
        QWidget* w = chip(place ? place->picture : QPixmap(), size, place ? lang::name(place->name) : QString(), differs ? changed[at] : QColor(90, 100, 122),
                          placeCard(was, at), placeCard(now, at));
        if (same && !differs) fade(w, 0.4);
        return w;
    };
    std::vector<QWidget*> under;
    auto* chain = new LinkedRow;
    for (const int at : tob::pact::kPathOrder) chain->add(node(at, at >= 6 ? 34 : 27));
    chain->finish();
    under.push_back(chain);
    if (const json& slots_ = inside(inside(*pact, "undetermined"), "slots"); slots_.is_array() && !slots_.empty()) {
        auto* extra = new LinkedRow;
        for (int i = 0; i < static_cast<int>(slots_.size()); ++i) extra->add(node(Change::kApart + i, 27));
        extra->finish();
        under.push_back(extra);
    }
    const int level = after ? c.countAfter : c.countBefore;
    return setup(chip(pactspiritImage(name), 46, lang::name(qs(name)), {}, pactCard(was), pactCard(now)), lang::name(qs(name)), level > 0 ? tr("Lv. %1").arg(level) : QString(), under);
}

void VersionChanges::addPacts(const std::vector<Change>& changes) {
    const theme::Tokens& t = theme::current();
    QVBoxLayout* v = nullptr;
    for (const Change& c : changes) {
        if (c.part != Part::Pactspirit) continue;
        if (!v) v = section(tr("Pactspirits"));
        const json *was = entryAt(before_, "pactspirits", c.atBefore), *now = entryAt(after_, "pactspirits", c.atAfter);
        v->addWidget(swapped(pactSetup(was, now, c, false), pactSetup(now, was, c, true)));
        if (was && now && !c.picks.empty()) {   // the swapped Fates by name, each with its slot
            auto* grid = new QGridLayout;
            grid->setHorizontalSpacing(12);
            grid->setVerticalSpacing(2);
            grid->setColumnStretch(4, 1);
            const auto fate = [](const std::string& n) { return n.empty() ? tr("No Fate") : lang::name(qs(n)); };
            for (const auto& p : c.picks) {
                const int r = grid->rowCount(), at = std::max(p.atBefore, p.atAfter);
                const QColor colour = p.before.empty() ? t.gain : p.after.empty() ? t.loss : t.gold;
                const QString place = pactPlace(at, p.atAfter >= 0 ? now : was);
                grid->addWidget(text(place, t.muted), r, 0);
                grid->addWidget(text(fate(p.before), t.text), r, 1);
                grid->addWidget(new Arrow(colour, kArrow), r, 2, Qt::AlignVCenter);
                grid->addWidget(text(p.before == p.after ? tr("other rolls") : fate(p.after), t.textStrong, true), r, 3);
                said_ << QString("%1: %2 -> %3").arg(place, qs(p.before), qs(p.after));
            }
            v->addLayout(grid);
        }
        v->addSpacing(6);
        say(c);
    }
}

void VersionChanges::addConfig(const std::vector<Change>& changes) {
    const theme::Tokens& t = theme::current();
    QVBoxLayout* v = nullptr;
    for (const Change& c : changes) {
        if (c.part != Part::Config && c.part != Part::CustomLines) continue;
        if (!v) v = section(tr("Config"));
        if (c.part == Part::Config) {
            auto* grid = new QGridLayout;
            grid->setHorizontalSpacing(12);
            grid->setVerticalSpacing(3);
            grid->setColumnStretch(4, 1);
            for (const std::string& name : c.changed) {
                const int r = grid->rowCount();
                grid->addWidget(text(configName(name), t.text), r, 0);
                grid->addWidget(text(configValue(before_, name), t.muted), r, 1);
                grid->addWidget(new Arrow(t.gold, kArrow), r, 2, Qt::AlignVCenter);
                grid->addWidget(text(configValue(after_, name), t.textStrong, true), r, 3);
                said_ << QString("%1: %2 -> %3").arg(configName(name), configValue(before_, name), configValue(after_, name));
            }
            v->addLayout(grid);
            continue;
        }
        v->addWidget(text(tr("Custom modifiers"), t.muted));
        const auto line = [&](const std::string& l, bool added) {
            auto* row = new QHBoxLayout;
            row->setSpacing(6);
            row->addWidget(text(added ? "+" : QString::fromUtf8("−"), added ? t.gain : t.loss, true), 0, Qt::AlignTop);
            auto* words = new keywords::Label(lang::line(qs(l)));
            words->setTextFormat(Qt::PlainText);
            words->setWordWrap(true);
            words->setStyleSheet("color: " + theme::css(t.text) + ";");
            row->addWidget(words, 1);
            v->addLayout(row);
        };
        for (const auto& l : c.removed) line(l, false);
        for (const auto& l : c.added) line(l, true);
        for (const auto& l : c.removed) said_ << "- " + qs(l);
        for (const auto& l : c.added) said_ << "+ " + qs(l);
    }
}

void VersionChanges::addBuild(const std::vector<Change>& changes) {
    const theme::Tokens& t = theme::current();
    QVBoxLayout* v = nullptr;
    for (const Change& c : changes) {
        if (c.part != Part::Loadout && c.part != Part::Notes) continue;
        if (!v) v = section(tr("Build"));
        if (c.part == Part::Notes) {
            v->addWidget(text(tr("The notes changed"), t.text));
            continue;
        }
        v->addWidget(text(tr("Loadouts"), t.muted));
        for (const auto& l : c.removed) v->addWidget(text(QString::fromUtf8("−  ") + qs(l), t.loss));
        for (const auto& l : c.added) v->addWidget(text("+  " + qs(l), t.gain));
    }
}

void VersionChanges::showNote(const QString& note) {
    hideCards();
    delete content_;
    content_ = new QWidget;
    column_ = new QVBoxLayout(content_);
    column_->setContentsMargins(2, 2, 8, 2);
    column_->setSpacing(10);
    said_.clear();
    if (!note.isEmpty()) {
        QLabel* l = text(note, theme::current().muted);
        l->setWordWrap(true);
        column_->addWidget(l);
        column_->addStretch(1);
        said_ << note;
    }
    layout()->addWidget(content_);
}

void VersionChanges::showChanges(const json& before, const json& after) {
    json compared;
    const std::vector<Change> changes = tob::versionChanges(before, after, &compared);
    if (changes.empty()) return showNote(tr("Nothing: they are the same."));
    showNote({});
    before_ = std::move(compared);
    after_ = after;
    addItems(changes);
    addHero(changes);
    addSkills(changes, false);
    addTalents(changes);
    addSlates(changes);
    addPacts(changes);
    addSkills(changes, true);
    addConfig(changes);
    addBuild(changes);
    column_->addStretch(1);
}
