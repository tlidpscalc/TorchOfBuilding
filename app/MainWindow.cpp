#include "MainWindow.h"
#include "AreaPage.h"

#include "BuildFiles.h"
#include "Preferences.h"
#include "ConfigPage.h"
#include "Effects.h"

#include "Editors.h"
#include "HeroEditor.h"
#include "TalentEditor.h"
#include "SlateEditor.h"
#include "SummaryPage.h"
#include "PactEditor.h"
#include "FollowerEditor.h"
#include "GameFolder.h"
#include "GameImages.h"
#include "KeywordNames.h"
#include "Keywords.h"
#include "Lang.h"
#include "HoverStyle.h"
#include "SkillBoard.h"
#include "ShareCode.h"
#include "ShareIds.h"
#include "DummyPage.h"
#include "NetherrealmPage.h"
#include "UpgradesPage.h"
#include "LoadoutBar.h"
#include "VersionsDialog.h"
#include "NotesPage.h"
#include "DefenceGlance.h"
#include "tob/Build.h"
#include "tob/Loadouts.h"
#include "tob/EmptyEntries.h"
#include "tob/SkillDps.h"
#include "tob/Versions.h"
#include "Feedback.h"
#include "BuildLinks.h"
#include "GameLog.h"
#include "GameItemsDialog.h"
#include "CheckColour.h"
#include "Theme.h"
#include "Wording.h"
#include "StatRows.h"
#include "TraitWords.h"
#include "EngineWords.h"

#include "tob/MinionDefence.h"
#include "tob/HitSurvival.h"
#include "tob/ModParser.h"
#include "tob/SkillDps.h"
#include "tob/Upgrades.h"

#include <QAction>
#include <QActionGroup>
#include <QPointer>
#include <QAbstractSpinBox>
#include <QAbstractTextDocumentLayout>
#include <QKeyEvent>
#include <QTextDocument>
#include <QTextEdit>
#include <QApplication>
#include <QCheckBox>
#include <QSignalBlocker>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGuiApplication>
#include <QCloseEvent>
#include <QColor>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequence>
#include <QLineEdit>
#include <QDateTime>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QStyle>
#include <QStatusBar>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabBar>
#include <QTabWidget>
#include <QIcon>
#include <QPixmap>
#include <QTableWidget>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QFrame>
#include <QTreeView>
#include <QPainter>
#include <QPainterPath>
#include <QStyledItemDelegate>
#include <QScrollBar>
#include <QSet>
#include <QRegularExpression>
#include <QTimer>
#include <QToolButton>
#include <QMenu>
#include <QFontDatabase>
#include <QToolBar>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>
#include <QEvent>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <set>

#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>
#endif

using namespace tob;

static QIcon importCheckIcon();   // with the import marks, below

namespace {

QString html(const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); }

// 7.941e12 -> "7.941T".
QString shortNumber(double v) {
    static const char* kSuffix[] = {"", "K", "M", "B", "T", "Qa", "Qi"};
    int i = 0;
    double a = std::abs(v);
    while (a >= 1000.0 && i < 6) {
        a /= 1000.0;
        v /= 1000.0;
        ++i;
    }
    return QString::number(v, 'f', i == 0 ? 1 : 3) + kSuffix[i];
}

QString autosavePath() { return QDir(prefs::dataFolder()).filePath("autosave.json"); }   // where unsaved changes go

nlohmann::json readJsonFile(const QString& path) {
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly)) throw std::runtime_error("cannot open " + QFileInfo(path).fileName().toStdString());
    const QByteArray text = in.readAll();   // whole: parsed from a stream it goes character by character
    return nlohmann::json::parse(text.cbegin(), text.cend());
}

// A table in data/json that may be missing: an empty object then.
nlohmann::json ownerTable(const QString& dataDir, const char* name) {
    if (const QString path = QDir(dataDir).filePath(QString("json/") + name); QFileInfo::exists(path)) try {
            if (nlohmann::json table = readJsonFile(path); table.is_object()) return table;
        } catch (const std::exception&) {
        }
    return nlohmann::json::object();
}

// The build as Copy share code and Share as link send it: with the app's DPS and the game's ids for each loadout
// (sharecode::withReport). The Pactspirit ids are read here, as the game-log import reads them.
nlohmann::json sharedBuild(const tob::GameData& data, const CraftData& craft, const QString& dataDir, const nlohmann::json& build) {
    shareids::IdIndex ids(data, craft.itemIds, ownerTable(dataDir, "pactspirit_ids_owner.json").value("servants", nlohmann::json::object()), craft.fates);
    ids.itemSections = [&craft](const nlohmann::json& item) { return craftLineSections(craft, item); };
    return sharecode::withReport(data, build, TOB_VERSION, &ids);
}

// A row of the Sheet or Calcs tree: text, value and the rows under it.
struct TreeNode {
    QString text, value;
    std::vector<TreeNode> kids;
};

constexpr int kValueRole = Qt::UserRole;
// The row's text and value as the engine wrote them, which the app may show in another language (EngineWords.h).
constexpr int kEnglishRole = Qt::UserRole + 1, kEnglishValueRole = Qt::UserRole + 2;

// Under a stat of your own that a minus improves ("Additional Damage Taken", "Life Regain Interval"): not red.
bool lessIsBetter(const QModelIndex& index) {
    for (QModelIndex i = index; i.isValid(); i = i.parent())
        if (const QString name = i.data(kEnglishRole).toString(); name.endsWith(" Taken") || name.endsWith(" Interval") || name.endsWith(" Interval Multiplier")) return true;
    return false;
}

// Paints the Sheet and Calcs trees like the in-game character sheet: group names as muted captions beside a thin rule,
// stats as rounded dark rows with the value right-aligned in bold, and their sources as lighter lines beside a guide.
// A row with rows under it, a group caption too, shows a chevron; a click opens it (see makeSheetTree).
class SheetDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    static int depth(const QModelIndex& index) {
        int d = 0;
        for (QModelIndex p = index.parent(); p.isValid(); p = p.parent()) ++d;
        return d;
    }

    // A row's fonts and where its name and value go, both on as many lines as they need (a player's request, 2026-12-30:
    // Calcs' long lines were cut off). A long value takes at most 60% of the row.
    struct Layout {
        QFont nameFont, valueFont;
        int nameWidth = 0, valueWidth = 0, textHeight = 0;
    };
    static constexpr int kTextLeft = 22, kTextRight = 12, kGap = 12;   // from the row's edges; between name and value
    static Layout layout(const QFont& font, const QModelIndex& index, int rowWidth) {
        const int d = depth(index);
        Layout l{font, font};
        if (d == 1) l.valueFont.setBold(true);
        if (d == 2 && index.model()->hasChildren(index)) l.nameFont.setBold(true);
        if (d > 2) {
            l.nameFont.setPointSizeF(l.nameFont.pointSizeF() * 0.95);
            l.valueFont.setPointSizeF(l.valueFont.pointSizeF() * 0.95);
        }
        const QFontMetrics nameMetrics(l.nameFont), valueMetrics(l.valueFont);
        auto height = [](const QFontMetrics& fm, const QString& text, int width) {
            return fm.horizontalAdvance(text) <= width ? fm.height()
                                                       : fm.boundingRect(QRect(0, 0, width, 100000), Qt::TextWordWrap, text).height();
        };
        const int room = std::max(40, rowWidth - kTextLeft - kTextRight);
        const QString value = index.data(kValueRole).toString();
        l.valueWidth = std::min(valueMetrics.horizontalAdvance(value), room * 3 / 5);
        l.nameWidth = room - (l.valueWidth > 0 ? l.valueWidth + kGap : 0);
        l.textHeight = std::max(height(nameMetrics, index.data(Qt::DisplayRole).toString(), l.nameWidth),
                                value.isEmpty() ? 0 : height(valueMetrics, value, l.valueWidth));
        return l;
    }

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int d = depth(index);
        const int h = QFontMetrics(option.font).height();
        if (d == 0) return {option.rect.width(), h + 18};
        const auto* view = qobject_cast<const QTreeView*>(option.widget);   // the option has no width yet
        const int width = view ? view->viewport()->width() - view->indentation() * d : option.rect.width();
        return {option.rect.width(), std::max(h, layout(option.font, index, width).textHeight) + (d == 1 ? 12 : 5)};
    }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const int d = depth(index);
        const QPalette& pal = option.palette;
        const QColor text = pal.color(QPalette::Text), window = pal.color(QPalette::Window);
        auto mix = [](const QColor& a, const QColor& b, double t) {
            return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                                    a.blueF() + (b.blueF() - a.blueF()) * t);
        };
        const bool hover = option.state & QStyle::State_MouseOver;
        const bool kids = index.model()->hasChildren(index);
        const auto* view = qobject_cast<const QTreeView*>(option.widget);
        const bool open = view && view->isExpanded(index);
        const QString name = index.data(Qt::DisplayRole).toString();
        const QString value = index.data(kValueRole).toString();
        const QRect r = option.rect;
        p->save();
        p->setRenderHint(QPainter::Antialiasing);

        // A chevron (right when closed, down when open) centred on (cx, cy), for rows with rows under them.
        auto chevron = [&](double cx, double cy, const QColor& ink) {
            const double s = 3.5;
            QPainterPath arrow;
            if (open) {
                arrow.moveTo(cx - s, cy - s / 2);
                arrow.lineTo(cx + s, cy - s / 2);
                arrow.lineTo(cx, cy + s / 2 + 1);
            } else {
                arrow.moveTo(cx - s / 2, cy - s);
                arrow.lineTo(cx + s / 2 + 1, cy);
                arrow.lineTo(cx - s / 2, cy + s);
            }
            arrow.closeSubpath();
            p->setPen(Qt::NoPen);
            p->setBrush(ink);
            p->drawPath(arrow);
        };

        if (d == 0) {   // group caption, with a chevron so it reads as one that opens (alpha feedback, 2026-11-01)
            QFont f = option.font;
            f.setBold(true);
            f.setPointSizeF(f.pointSizeF() * 1.05);
            const QFontMetrics fm(f);
            const QRect t = r.adjusted(kids ? 20 : 6, 0, -6, -4);
            const QColor ink = mix(text, window, hover && kids ? 0.2 : 0.42);
            const double y = t.bottom() - fm.height() / 2.0 + 1;
            if (kids) chevron(r.left() + 10, y, ink);
            p->setFont(f);
            p->setPen(ink);
            p->drawText(t, Qt::AlignLeft | Qt::AlignBottom, name);
            p->setPen(QPen(mix(text, window, 0.82), 1));
            p->drawLine(QPointF(t.left() + fm.horizontalAdvance(name) + 10, y), QPointF(t.right(), y));
            p->restore();
            return;
        }

        const Layout l = layout(option.font, index, r.width());
        QColor nameInk = text, valueInk = text;
        const int left = r.left() + 8;
        if (d == 1) {   // a stat: a rounded row like the game's
            QColor fill = mix(window, text, 0.07);
            if (hover && kids) fill = mix(fill, pal.color(QPalette::Highlight), 0.18);
            p->setPen(Qt::NoPen);
            p->setBrush(fill);
            p->drawRoundedRect(QRectF(r).adjusted(3, 2, -4, -2), theme::radiusSmall(), theme::radiusSmall());
        } else {        // a source kind (depth 2) or a single source (deeper): lighter, beside a guide line
            p->setPen(QPen(mix(text, window, 0.8), 1));
            p->drawLine(QPointF(r.left() + 2.5, r.top()), QPointF(r.left() + 2.5, r.bottom() + 1));
            nameInk = valueInk = mix(text, window, d == 2 ? 0.18 : 0.38);
            if (hover && kids) {
                p->setPen(Qt::NoPen);
                p->setBrush(mix(window, pal.color(QPalette::Highlight), 0.15));
                const int round = std::min(3, theme::radiusSmall());
                p->drawRoundedRect(QRectF(r).adjusted(5, 1, -4, -1), round, round);
            }
        }
        if (value.startsWith('-') && !lessIsBetter(index)) valueInk = theme::current().loss;

        if (kids) chevron(left + 4, r.center().y() + 0.5, mix(nameInk, window, 0.3));

        // A text that fits is drawn on one line whatever its last pixel: only a longer one wraps, as `layout` measured it.
        auto draw = [&](const QFont& font, const QColor& ink, const QRect& box, Qt::Alignment side, const QString& what) {
            const bool wraps = QFontMetrics(font).horizontalAdvance(what) > box.width();
            p->setFont(font);
            p->setPen(ink);
            p->drawText(box, int(side | Qt::AlignVCenter) | (wraps ? Qt::TextWordWrap : Qt::TextSingleLine | Qt::TextDontClip), what);
        };
        if (!value.isEmpty())
            draw(l.valueFont, valueInk, QRect(r.right() - kTextRight - l.valueWidth, r.top(), l.valueWidth, r.height()), Qt::AlignRight, value);
        draw(l.nameFont, nameInk, QRect(r.left() + kTextLeft, r.top(), l.nameWidth, r.height()), Qt::AlignLeft, name);
        p->restore();
    }
};

// A tree drawn by SheetDelegate: one column, no header, no selection; a click opens or closes a row. Qt's own branch
// arrows are left out (the delegate draws a chevron in the row).
class SheetTree : public QTreeWidget {
protected:
    // Another width wraps the rows elsewhere, so their heights are worked out again.
    void resizeEvent(QResizeEvent* e) override {
        QTreeWidget::resizeEvent(e);
        if (e->size().width() != e->oldSize().width()) scheduleDelayedItemsLayout();
    }
    void drawBranches(QPainter*, const QRect&, const QModelIndex&) const override {}
};

QTreeWidget* makeSheetTree() {
    auto* tree = new SheetTree;
    tree->setColumnCount(1);
    tree->setHeaderHidden(true);
    tree->setRootIsDecorated(false);
    tree->setIndentation(12);
    tree->setItemDelegate(new SheetDelegate(tree));
    tree->setSelectionMode(QAbstractItemView::NoSelection);
    tree->setFocusPolicy(Qt::NoFocus);
    tree->setMouseTracking(true);
    tree->setFrameShape(QFrame::NoFrame);
    tree->setExpandsOnDoubleClick(false);
    QObject::connect(tree, &QTreeWidget::itemClicked, tree, [](QTreeWidgetItem* item) {
        if (item->childCount() > 0) item->setExpanded(!item->isExpanded());
    });
    return tree;
}

// Refills a tree whose top rows are group captions. Rows the user expanded stay expanded across refills (by
// their path of texts); on the first fill the groups in `openGroups` start open (every group when empty).
// Every row starts with a capital letter (Wording.h).
void capitalRows(std::vector<TreeNode>& nodes) {
    for (TreeNode& n : nodes) {
        n.text = wording::capital(n.text);
        capitalRows(n.kids);
    }
}

void fillTree(QTreeWidget* tree, std::vector<TreeNode> groups, const QSet<QString>& openGroups) {
    capitalRows(groups);
    const bool first = !tree->property("filled").toBool();
    QSet<QString> open;
    std::function<void(const QTreeWidgetItem*, const QString&)> remember = [&](const QTreeWidgetItem* item, const QString& path) {
        if (item->isExpanded()) open.insert(path);
        for (int i = 0; i < item->childCount(); ++i) remember(item->child(i), path + "\n" + item->child(i)->data(0, kEnglishRole).toString());
    };
    for (int g = 0; g < tree->topLevelItemCount(); ++g) remember(tree->topLevelItem(g), tree->topLevelItem(g)->data(0, kEnglishRole).toString());
    const int scroll = tree->verticalScrollBar()->value();
    tree->setUpdatesEnabled(false);
    tree->clear();
    std::function<void(QTreeWidgetItem*, const TreeNode&, const QString&)> build =
        [&](QTreeWidgetItem* parent, const TreeNode& node, const QString& path) {
            const QString text = wording::capital(enginewords::shown(node.text)), value = enginewords::shown(node.value);
            auto* item = new QTreeWidgetItem(parent, {text});
            item->setData(0, kValueRole, value);
            item->setData(0, kEnglishRole, node.text);
            item->setData(0, kEnglishValueRole, node.value);
            item->setToolTip(0, value.isEmpty() ? text : text + ": " + value);
            for (const TreeNode& kid : node.kids) build(item, kid, path + "\n" + kid.text);
            item->setExpanded(open.contains(path));
        };
    for (const TreeNode& g : groups) {
        auto* group = new QTreeWidgetItem(tree, {wording::capital(enginewords::shown(g.text))});
        group->setData(0, kEnglishRole, g.text);
        for (const TreeNode& kid : g.kids) build(group, kid, g.text + "\n" + kid.text);
        group->setExpanded(first ? openGroups.isEmpty() || openGroups.contains(g.text) : open.contains(g.text));
    }
    tree->setProperty("filled", true);
    tree->setUpdatesEnabled(true);
    tree->verticalScrollBar()->setValue(scroll);
}

// Shows only the rows that match the tree's search text (its "search" property; case-insensitive, in a row's text or
// value, as shown or in English), with the rows above them, opened so the match shows, and everything under a matching row. The rows that
// were open before a search are open again once it is cleared.
// The Sheet's groups on its Defense tab; every other one is on Damage (owner, 2026-12-29: as the game's sheet).
bool onDefenseTab(const QTreeWidgetItem* group) {
    static const QSet<QString> kDefense{"Defense", "Barrier", "Recovery", "Mana"};
    return kDefense.contains(group->data(0, kEnglishRole).toString());
}

void filterTree(QTreeWidget* tree) {
    const QString text = tree->property("search").toString().trimmed();
    std::function<QString(const QTreeWidgetItem*)> pathOf = [&](const QTreeWidgetItem* item) {
        const QString own = item->data(0, kEnglishRole).toString();
        return item->parent() ? pathOf(item->parent()) + "\n" + own : own;
    };
    std::function<void(QTreeWidgetItem*, const std::function<void(QTreeWidgetItem*)>&)> each =
        [&](QTreeWidgetItem* item, const std::function<void(QTreeWidgetItem*)>& f) {
            f(item);
            for (int i = 0; i < item->childCount(); ++i) each(item->child(i), f);
        };
    auto all = [&](const std::function<void(QTreeWidgetItem*)>& f) {
        for (int g = 0; g < tree->topLevelItemCount(); ++g) each(tree->topLevelItem(g), f);
    };
    tree->setUpdatesEnabled(false);
    if (text.isEmpty()) {
        const QStringList before = tree->property("openBeforeSearch").toStringList();
        const bool searched = tree->property("searched").toBool();
        all([&](QTreeWidgetItem* item) {
            item->setHidden(false);
            if (searched) item->setExpanded(before.contains(pathOf(item)));
        });
        if (const QVariant tab = tree->property("defenseTab"); tab.isValid())   // the Sheet: its open tab's groups
            for (int g = 0; g < tree->topLevelItemCount(); ++g) tree->topLevelItem(g)->setHidden(onDefenseTab(tree->topLevelItem(g)) != tab.toBool());
        tree->setProperty("searched", false);
    } else {
        if (!tree->property("searched").toBool()) {
            QStringList open;
            all([&](QTreeWidgetItem* item) {
                if (item->isExpanded()) open << pathOf(item);
            });
            tree->setProperty("openBeforeSearch", open);
            tree->setProperty("searched", true);
        }
        auto matches = [&](const QTreeWidgetItem* item) {
            for (const int role : {int(Qt::DisplayRole), kValueRole, kEnglishRole, kEnglishValueRole})
                if (item->data(0, role).toString().contains(text, Qt::CaseInsensitive)) return true;
            return false;
        };
        // Returns whether the item or a row under it matches; `shown` is true under a matching row.
        std::function<bool(QTreeWidgetItem*, bool)> visit = [&](QTreeWidgetItem* item, bool shown) {
            const bool self = matches(item);
            bool below = false;
            for (int i = 0; i < item->childCount(); ++i) below = visit(item->child(i), shown || self) || below;
            item->setHidden(!(shown || self || below));
            item->setExpanded(below);
            return self || below;
        };
        for (int g = 0; g < tree->topLevelItemCount(); ++g) visit(tree->topLevelItem(g), false);
    }
    tree->setUpdatesEnabled(true);
}

// A tree with a search box above it (see filterTree).
QWidget* withSearch(QTreeWidget* tree, const QString& hint) {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 4, 0, 0);
    auto* search = new QLineEdit;
    search->setPlaceholderText(hint);
    search->setClearButtonEnabled(true);
    layout->addWidget(search);
    layout->addWidget(tree, 1);
    QObject::connect(search, &QLineEdit::textChanged, tree, [tree](const QString& t) {
        tree->setProperty("search", t);
        filterTree(tree);
    });
    return page;
}

// The Sheet's Damage and Defense tabs over its page (owner, 2026-12-29). One tree holds both, so a search finds rows of either.
// The third, Area, is a page of its own (AreaPage.h).
QWidget* withSheetTabs(QWidget* page, QTreeWidget* tree, QWidget* area) {
    auto* wrap = new QWidget;
    auto* layout = new QVBoxLayout(wrap);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto* tabs = new QTabBar;
    tabs->setObjectName("sheetParts");
    tabs->setDrawBase(false);
    tabs->setExpanding(true);
    tabs->addTab(MainWindow::tr("Damage"));
    tabs->addTab(MainWindow::tr("Defense"));
    tabs->addTab(MainWindow::tr("Area"));
    layout->addWidget(tabs);
    auto* pages = new QStackedWidget;
    pages->addWidget(page);
    pages->addWidget(area);
    layout->addWidget(pages, 1);
    tree->setProperty("defenseTab", false);
    QObject::connect(tabs, &QTabBar::currentChanged, tree, [tree, pages](int at) {
        pages->setCurrentIndex(at == 2 ? 1 : 0);
        if (at == 2) return;
        tree->setProperty("defenseTab", at == 1);
        filterTree(tree);
        if (tree->property("search").toString().trimmed().isEmpty()) tree->verticalScrollBar()->setValue(0);
    });
    return wrap;
}

// A stat's sources nested by kind: "Talents: Goddess_of_Knowledge" goes under a "Talents" row, with that kind's total
// (a sum, or a product for additional bonuses, where sources naming the same bucket, "+50% additional (tangle damage
// enhancement)", add up first). Sources without a kind ("Base") stay directly under the stat.
// Where a source's kind ends ("Gear: Helmet"): its first ": " outside brackets, or -1.
qsizetype kindEnd(const QString& text) {
    int depth = 0;
    for (qsizetype i = 0; i + 1 < text.size(); ++i) {
        if (text[i] == '(') ++depth;
        else if (text[i] == ')') --depth;
        else if (depth == 0 && text[i] == ':' && text[i + 1] == ' ') return i;
    }
    return -1;
}

std::vector<TreeNode> nestSources(const tob::GameData& data, const std::vector<tob::SheetSource>& sources) {
    std::vector<TreeNode> out;
    std::map<QString, std::size_t> kinds;
    for (const tob::SheetSource& src : sources) {
        const QString text = wording::source(data, QString::fromStdString(src.source).replace('_', ' '));
        const QString value = QString::fromStdString(src.value);
        const qsizetype colon = kindEnd(text);
        if (colon < 0) {
            out.push_back({text, value, {}});
            continue;
        }
        const QString kind = text.left(colon);
        auto [it, added] = kinds.try_emplace(kind, out.size());
        if (added) out.push_back({kind, {}, {}});
        out[it->second].kids.push_back({text.mid(colon + 2), value, {}});
    }
    for (TreeNode& kind : out) {
        if (kind.kids.empty()) continue;
        const bool additional = kind.kids.front().value.contains("additional");
        const bool percent = kind.kids.front().value.contains('%');
        double total = additional ? 1.0 : 0.0;
        std::map<QString, double> buckets;
        static const QRegularExpression kBucket(R"(\(([^)]+)\)$)");
        for (const TreeNode& k : kind.kids) {
            const double v = QStringView(k.value).left(k.value.indexOf(QRegularExpression("[^-+0-9.e]"))).toDouble();
            if (!additional) total += v;
            else if (const QRegularExpressionMatch b = kBucket.match(k.value); b.hasMatch()) buckets[b.captured(1)] += v;
            else total *= 1.0 + v / 100.0;
        }
        for (const auto& [name, sum] : buckets) total *= 1.0 + sum / 100.0;
        kind.value = additional ? QString("x%1").arg(total, 0, 'f', 3)
                                : QString("%1%2%3").arg(total >= 0 ? "+" : "").arg(total, 0, std::abs(total) >= 1000.0 ? 'f' : 'g', std::abs(total) >= 1000.0 ? 0 : 4).arg(percent ? "%" : "");
    }
    return out;
}

// Fusion style with the theme's palette, the same on every Windows version.
// Windows draws the title bar itself; DWM switches it to dark (Windows 10 20H1+ and 11).
bool g_darkTitleBars = false;

void setTitleBarDark(QWidget* window, bool dark) {
#ifdef Q_OS_WIN
    const HWND hwnd = reinterpret_cast<HWND>(window->winId());
    const BOOL value = dark ? TRUE : FALSE;
    constexpr DWORD kUseImmersiveDarkMode = 20;   // DWMWA_USE_IMMERSIVE_DARK_MODE
    DwmSetWindowAttribute(hwnd, kUseImmersiveDarkMode, &value, sizeof(value));
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);   // redraw now
#else
    (void)window;
    (void)dark;
#endif
}

// Gives every window shown later (dialogs, message boxes) the current title bar.
class TitleBarFilter : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* object, QEvent* event) override {
        // Only real windows and dialogs: tooltips, menus and dropdown lists are windows too, and
        // forcing a frame redraw on them hides them again straight away.
        if (event->type() == QEvent::Show)
            if (auto* w = qobject_cast<QWidget*>(object); w && w->isWindow()) {
                const Qt::WindowType type = w->windowType();
                if (type == Qt::Window || type == Qt::Dialog) setTitleBarDark(w, g_darkTitleBars);
            }
        return false;
    }
};

// Ctrl+Z / Ctrl+Y: a text, number or search box keeps them only while it has typing of its own to undo or redo; else
// they go on to the build's Undo and Redo. (Qt's boxes take them whenever they are editable, so with the focus left
// in any box the build's Undo never ran: alpha feedback, 2026-11-01.)
class UndoKeyFilter : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* object, QEvent* event) override {
        if (event->type() != QEvent::ShortcutOverride) return false;
        auto* key = static_cast<QKeyEvent*>(event);
        const bool undo = key->matches(QKeySequence::Undo), redo = key->matches(QKeySequence::Redo);
        auto* widget = qobject_cast<QWidget*>(object);
        if ((!undo && !redo) || !widget) return false;
        QLineEdit* line = qobject_cast<QLineEdit*>(widget);
        if (auto* spin = qobject_cast<QAbstractSpinBox*>(widget); !line && spin) line = spin->findChild<QLineEdit*>();
        if (auto* combo = qobject_cast<QComboBox*>(widget); !line && combo) line = combo->lineEdit();
        const QTextDocument* doc = nullptr;
        bool readOnly = false;
        if (auto* plain = qobject_cast<QPlainTextEdit*>(widget)) doc = plain->document(), readOnly = plain->isReadOnly();
        if (auto* text = qobject_cast<QTextEdit*>(widget)) doc = text->document(), readOnly = text->isReadOnly();
        bool own = false;
        if (line) own = !line->isReadOnly() && (undo ? line->isUndoAvailable() : line->isRedoAvailable());
        else if (doc) own = !readOnly && (undo ? doc->isUndoAvailable() : doc->isRedoAvailable());
        else return false;
        if (own) return false;
        key->ignore();   // not taken: the shortcut goes to the window's Undo / Redo
        return true;
    }
};

// Whether the edit being made comes from a finished click or drop, and not from typing, the wheel or a button still held (a
// slider, a spin box's arrow): the window recalculates at once after a click and waits for a pause in the rest (owner,
// 2026-12-22). `released` runs as a click ends, for an edit made while the button was down.
class ClickWatch : public QObject {
public:
    ClickWatch(QObject* parent, std::function<void()> released) : QObject(parent), released_(std::move(released)) {}
    bool clicked() const { return clicked_; }
    bool eventFilter(QObject*, QEvent* event) override {
        switch (event->type()) {
        case QEvent::MouseButtonRelease:
        case QEvent::Drop:
            clicked_ = true;
            released_();
            break;
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
        case QEvent::Wheel:
        case QEvent::KeyPress:
        case QEvent::InputMethod: clicked_ = false; break;
        default: break;
        }
        return false;
    }

private:
    std::function<void()> released_;
    bool clicked_ = false;
};

nlohmann::json emptyBuild() {
    return {{"schema", 1},
            {"skills", {{"main", ""}, {"active", nlohmann::json::array()}, {"passive", nlohmann::json::array()}}},
            {"items", nlohmann::json::array()},
            {"config", {{"flags", nlohmann::json::array()}, {"vars", nlohmann::json::object()}}}};
}

} // namespace

// The chosen theme and App style (Theme.h): the palette and style sheet, and the title bars (dark themes dark).
void MainWindow::applyTheme(const QString& id, theme::Shape shape) {
    static TitleBarFilter* filter = [] {
        auto* f = new TitleBarFilter(qApp);
        qApp->installEventFilter(f);
        return f;
    }();
    (void)filter;
    if (!dynamic_cast<HoverStyle*>(QApplication::style())) QApplication::setStyle(new HoverStyle);
    theme::apply(id, shape);
    g_darkTitleBars = theme::current().dark;
    for (QWidget* w : QApplication::topLevelWidgets())
        if (w->isVisible() && (w->windowType() == Qt::Window || w->windowType() == Qt::Dialog)) setTitleBarDark(w, g_darkTitleBars);
}

// The tables the Hero page reads with the crafting data besides tlidb's: the owner's hand-kept Hero Memory tiers seen
// in game that tlidb lacks, where the game draws linked trait trees (from the owner's screenshots) and each tree's
// shorthand (Y3), and the game's
// Hero Memory base stat values by rarity and level (tools/scraper/memory_base_stats.py).
static void addOwnerTables(nlohmann::json& crafting, const QDir& json) {
    for (const char* name : {"memory_tiers_owner", "hero_tree_layouts_owner", "hero_shorthand_owner", "memory_base_stats"})
        if (const QString file = json.filePath(QString(name) + ".json"); QFile::exists(file)) crafting[name] = readJsonFile(file);
}

// The data files, read while the window sets itself up (2026-12-22: one after the other they were a fifth of the start). An
// error in one comes out of its get().
struct DataFiles {
    std::future<GameData> engine;
    std::future<CraftData> editors;
};

CraftData readCraftData(const QDir& json) {
    CraftData d;
    const auto optional = [&json](const char* name) {
        const QString file = json.filePath(name);
        return QFile::exists(file) ? readJsonFile(file) : nlohmann::json();
    };
    // The two biggest files, each beside the rest.
    auto gearTypes = std::async(std::launch::async, [&json, &optional] {
        nlohmann::json types = readJsonFile(json.filePath("gear_types.json"));
        // The game's affix tiers tlidb leaves out (tools/scraper/affix_tiers.py).
        if (const nlohmann::json tiers = optional("affix_tiers.json"); !tiers.is_null()) addAffixTiers(types, tiers);
        return types;
    });
    auto itemIds = std::async(std::launch::async, [&optional] {
        nlohmann::json ids = optional("item_ids.json");
        // The game's hero ids (hand-kept), read with the item ids.
        if (const nlohmann::json heroes = optional("hero_ids_owner.json"); !heroes.is_null() && ids.is_object())
            ids["heroes"] = heroes.value("heroes", nlohmann::json::object());
        return ids;
    });
    d.legendaries = readJsonFile(json.filePath("legendaries.json"));
    // The lower tiers tlidb leaves out (tools/scraper/legendary_tiers.py).
    if (const nlohmann::json tiers = optional("legendary_tiers.json"); !tiers.is_null()) addLegendaryTiers(d.legendaries, tiers);
    d.vorax = readJsonFile(json.filePath("vorax.json"));
    d.crafting = readJsonFile(json.filePath("crafting.json"));
    addOwnerTables(d.crafting, json);
    d.prisms = readJsonFile(json.filePath("prisms.json"));
    d.slates = readJsonFile(json.filePath("slates.json"));
    d.pactspirits = readJsonFile(json.filePath("pactspirits.json"));
    d.fates = readJsonFile(json.filePath("fates.json"));
    d.followers = {{"letters", readJsonFile(json.filePath("followers.json"))}, {"mods", readJsonFile(json.filePath("follower_mods.json"))}};
    d.affixStats = optional("affix_stats.json");
    d.gearTypes = gearTypes.get();
    d.itemIds = itemIds.get();
    return d;
}

static DataFiles startReading(const QString& dataDir) {
    if (dataDir.isEmpty()) return {};
    return {std::async(std::launch::async, [dir = std::filesystem::path(dataDir.toStdWString())] { return GameData::load(dir); }),
            std::async(std::launch::async, [dir = QDir(QDir(dataDir).filePath("json"))] { return readCraftData(dir); })};
}

// The pages first, while the game data and the build are still here (issue #3, 2026-12-03): their background jobs (the
// Config tab's passes, the editors' ranked lists) run buildDps on data_, and each page's destructor waits for its jobs.
// Left to QObject, they were deleted after data_, and a job still running read freed memory.
MainWindow::~MainWindow() {
    std::vector<QPointer<QWidget>> pages;
    for (QWidget* page : findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) pages.emplace_back(page);
    for (const QPointer<QWidget>& page : pages) delete page.data();   // null if another page's deletion took it
    delete gameItems_;   // this run's price-checked items go with the window
}

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent), state_(std::make_unique<tob::BuildState>()) {
    pickSeason();   // dataDir_ (MainWindowSeason.cpp)
    DataFiles files = startReading(dataDir_);
    // The toolbar: File, Undo and Redo, then Import / Share, View and Help as drop-downs (the build's name is in the
    // window title).
    auto* toolbar = addToolBar(tr("Build"));
    toolbar->setMovable(false);
    auto dropDown = [toolbar](const QString& text) {
        auto* button = new QToolButton;
        button->setText(text);
        button->setPopupMode(QToolButton::InstantPopup);
        // No arrow (testers): the app style sheet's QToolBar rule (Theme.cpp).
        auto* menu = new QMenu(button);
        button->setMenu(menu);
        toolbar->addWidget(button);
        return menu;
    };
    QMenu* file = dropDown(tr("File"));
    QAction* newAction = file->addAction(tr("New"));
    QAction* open = file->addAction(tr("Open..."));
    // Recent builds: the last ten opened or saved, newest first.
    recentMenu_ = file->addMenu(tr("Recent"));
    connect(recentMenu_, &QMenu::aboutToShow, this, &MainWindow::fillRecentMenu);
    file->addSeparator();
    QAction* save = file->addAction(tr("Save"));
    QAction* saveAs = file->addAction(tr("Save as..."));
    QAction* reload = file->addAction(tr("Reload"));
    // A drop-down's actions are only in a hidden menu: on the window too, so their shortcuts work.
    addActions({newAction, open, save, saveAs});
    newAction->setShortcut(QKeySequence::New);
    open->setShortcut(QKeySequence::Open);
    save->setShortcut(QKeySequence::Save);
    saveAs->setShortcut(QKeySequence::SaveAs);
    connect(newAction, &QAction::triggered, this, &MainWindow::newBuild);
    connect(open, &QAction::triggered, this, &MainWindow::openBuild);
    connect(save, &QAction::triggered, this, &MainWindow::saveBuild);
    connect(saveAs, &QAction::triggered, this, &MainWindow::saveBuildAs);
    connect(reload, &QAction::triggered, this, [this] {
        if (!currentPath().isEmpty() && confirmDiscard()) loadBuildPath(buildPath_);
    });
    // Undo / Redo of build edits. A text box being typed in keeps Ctrl+Z for its own text (UndoKeyFilter).
    qApp->installEventFilter(new UndoKeyFilter(this));
    undoAction_ = toolbar->addAction(tr("Undo"));
    redoAction_ = toolbar->addAction(tr("Redo"));
    undoAction_->setObjectName("undo");
    undoAction_->setShortcut(QKeySequence::Undo);
    redoAction_->setShortcut(QKeySequence::Redo);
    undoAction_->setToolTip(tr("Undo the last change to the build (Ctrl+Z)"));
    redoAction_->setToolTip(tr("Redo the change undone last (Ctrl+Y)"));
    connect(undoAction_, &QAction::triggered, this, [this] { undoRedo(false); });
    connect(redoAction_, &QAction::triggered, this, [this] { undoRedo(true); });
    updateHistoryActions();
    // Import / Share: the character from the game's log, and share codes (the whole build as one line of text, to
    // paste in a chat).
    QMenu* share = dropDown(tr("Import / Share"));
    share->setToolTipsVisible(true);
    QAction* gameImport = gameImport_ = share->addAction(tr("Import from game..."));
    gameImport->setObjectName("gameImport");
    QAction* importCode = share->addAction(tr("Import share code or link..."));
    importCode->setObjectName("importCode");
    importCode->setToolTip(tr("Open a build from a share code or a TLI Companion build link"));
    share->addSeparator();
    addShareCodes(share);   // Copy share code (MainWindowVersions.cpp)
    QAction* shareLink = share->addAction(tr("Share as link..."));
    shareLink->setObjectName("shareLink");
    shareLink->setToolTip(tr("Upload this build to TLI Companion and get a short link to post (asks first)"));
    shareLink->setVisible(buildlinks::enabled());
    connect(shareLink, &QAction::triggered, this, [this] { if (loaded_) buildlinks::shareDialog(this, sharedNow(), versions_, buildPath_); });
    connect(importCode, &QAction::triggered, this, [this] {
        if (!confirmDiscard()) return;
        const auto build = buildlinks::importDialog(this);   // a code, or a link fetched first
        if (!build || opensInItsSeason(*build, {}, true, {})) return;
        buildPath_.clear();
        setBuild(*build);
        setDirty(true);   // not saved anywhere yet
    });
    // The character from the game's own log: the game writes it there on login. The dialog picks which tabs to
    // replace and holds the game folder setting.
    gameImport->setToolTip(tr("Replace the ticked parts of the build (hero, talents, slates, Pactspirits, skills, gear) with "
                           "your character's, read from the game's log (log in to the character first)"));
    connect(gameImport, &QAction::triggered, this, [this] { openGameImport(); });
    applyTheme(theme::saved(), theme::savedShape());
    // The results' rich text (the DPS rows, the build's summary) takes the theme's colours when written: again on a switch.
    theme::onChange(this, [this] {
        recalculate();
        // Tabs marked by an import's checks take the new theme's amber.
        if (auto* tabs = findChild<QTabWidget*>("editTabs"))
            for (int i = 0; i < tabs->count(); ++i)
                if (!tabs->tabIcon(i).isNull() && tabs->tabBar()->tabTextColor(i).isValid()) {
                    tabs->tabBar()->setTabTextColor(i, checkcolour::colour());
                    tabs->setTabIcon(i, importCheckIcon());
                }
    });
    addVersionsMenu(dropDown(tr("Build Snapshot")));   // MainWindowVersions.cpp
    QAction* settings = toolbar->addAction(tr("Settings"));
    settings->setObjectName("openSettings");
    connect(settings, &QAction::triggered, this, &MainWindow::openSettings);
    // Help: the patch notes (also shown once when a new version first opens), the read-me and About (the fan-made notice).
    QMenu* help = dropDown(tr("Help"));
    connect(help->addAction(tr("Patch notes")), &QAction::triggered, this, [this] { showTextFile("PATCH_NOTES.txt", tr("Patch notes")); });
    connect(help->addAction(tr("Read me")), &QAction::triggered, this, [this] { showTextFile("README.txt", tr("Read me")); });
    connect(help->addAction(tr("About TorchOfBuilding")), &QAction::triggered, this, [this] {
        QMessageBox::about(this, tr("About TorchOfBuilding"),
                           "<h3>TorchOfBuilding " TOB_VERSION "</h3>" +
                           tr("<p>An offline build planner and DPS calculator for Torchlight Infinite.</p>"
                           "<p>TorchOfBuilding is a free, fan-made tool. It is not made, endorsed or supported by XD Inc., "
                           "the developer and publisher of Torchlight Infinite. Torchlight Infinite, its names and its art "
                           "belong to XD Inc.</p>"));
    });
    addFeedbackMenus(help);   // Report a bug (MainWindowFeedback.cpp)
    addUpdateMenus(help);     // Check for updates (MainWindowUpdate.cpp)
    startLinks();             // torchofbuilding:// links (MainWindowLinks.cpp)
    startAutoDps();           // Settings > Auto-update DPS (MainWindowAutoDps.cpp)

    recalcTimer_ = new QTimer(this);
    recalcTimer_->setSingleShot(true);
    connect(recalcTimer_, &QTimer::timeout, this, &MainWindow::recalculatePending);
    // Typing recalculates once it pauses, a click right away (startRecalcTimer).
    auto* clicks = new ClickWatch(this, [this] {
        if (recalcTimer_->isActive()) startRecalcTimer(true);
    });
    qApp->installEventFilter(clicks);
    lastInputClicked_ = [clicks] { return clicks->clicked(); };
    // Unsaved changes are written aside every minute (Settings > Builds), and offered back after a crash.
    autosaveTimer_ = new QTimer(this);
    setAutosaveInterval();
    connect(autosaveTimer_, &QTimer::timeout, this, &MainWindow::writeAutosave);
    autosaveTimer_->start();

    // Config tab: the build's switches and values, laid out as Path of Building's (ConfigPage.h).
    configPage_ = new ConfigPage;
    configPage_->setBuild(&build_);
    connect(configPage_, &ConfigPage::changed, this, &MainWindow::buildEdited);

    auto* editTabs = new QTabWidget;
    editTabs->setObjectName("editTabs");   // an update reopens on the same tabs (MainWindowUpdate.cpp)
    editTabs->setMinimumWidth(420);

    // The results.
    output_ = new StatRows;
    output_->onLink = [this](const QString&) { showUnsupported(); };
    sheet_ = makeSheetTree();
    sheet_->setObjectName("sheetTree");
    calcs_ = makeSheetTree();
    calcs_->setObjectName("calcsTree");
    auto* resultTabs = resultTabs_ = new QTabWidget;
    resultTabs->setObjectName("resultTabs");
    // Main: DPS and Defences at a glance, half the height each however many skills count (owner, 2026-12-24).
    auto* mainPage = new QWidget;
    auto* mainLayout = new QVBoxLayout(mainPage);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    auto heading = [](const QString& text) {
        auto* label = new QLabel(text);
        QFont f = label->font();
        f.setBold(true);
        f.setPointSizeF(f.pointSizeF() * 1.15);
        label->setFont(f);
        label->setContentsMargins(6, 6, 6, 0);
        return label;
    };
    auto* dpsHalf = new QWidget;
    auto* dpsLayout = new QVBoxLayout(dpsHalf);
    dpsLayout->setContentsMargins(0, 0, 0, 0);
    dpsLayout->addWidget(heading(tr("DPS")));
    output_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);   // the headline: as tall as its text
    dpsLayout->addWidget(output_);
    dpsLayout->addWidget(makeDpsList(), 1);
    mainLayout->addWidget(dpsHalf, 1);
    // "Defences" with the button that turns its Max hit column to hits that crit (owner, 2026-12-22); normal hits by default.
    auto* defenceHead = new QHBoxLayout;
    defenceHead->setContentsMargins(0, 0, 6, 0);
    defenceHead->addWidget(heading(tr("Defences")));
    defenceHead->addStretch(1);
    maxHitCrit_ = new QPushButton(tr("Max hit (crit)"));
    maxHitCrit_->setObjectName("maxHitCrit");
    maxHitCrit_->setCheckable(true);
    maxHitCrit_->setToolTip(tr("Show the biggest hit you survive when it is a Critical Strike; off shows a normal hit"));
    auto styleButton = [button = maxHitCrit_] {
        const theme::Tokens& t = theme::current();
        button->setStyleSheet(QString("QPushButton { color: %1; background: %2; border: 1px solid %3; border-radius: %4px; padding: 3px 12px; }"
                                      "QPushButton:hover { border-color: %5; }"
                                      "QPushButton:checked { color: %6; background: %5; border-color: %5; font-weight: 600; }")
                                  .arg(theme::css(t.text), theme::css(t.alternate), theme::css(t.border))
                                  .arg(theme::radiusSmall())
                                  .arg(theme::css(t.gold), theme::css(t.goldText)));
    };
    styleButton();
    theme::onChange(maxHitCrit_, styleButton);
    connect(maxHitCrit_, &QPushButton::toggled, this, [this] { showDefenceRows(); });
    defenceHead->addWidget(maxHitCrit_);
    // The lower half: the Life and Mana orbs, and the other defences under them.
    auto* defencePage = new QWidget;
    auto* defenceLayout = new QVBoxLayout(defencePage);
    defenceLayout->setContentsMargins(0, 0, 0, 0);
    defenceLayout->setSpacing(0);
    defenceLayout->addLayout(defenceHead);
    defences_ = new DefenceGlance;
    defenceLayout->addWidget(defences_);
    defenceStats_ = new StatRows;
    defenceLayout->addWidget(StatRows::scrolling(defenceStats_), 1);
    mainLayout->addWidget(defencePage, 1);
    resultTabs->addTab(mainPage, tr("Main"));
    // The Sheet and Calcs show one skill: the main skill, or one ticked "Full DPS" on the Skills tab.
    auto withSkillPicker = [this](QWidget* page, QComboBox*& picker, const QString& name) {
        auto* wrap = new QWidget;
        auto* v = new QVBoxLayout(wrap);
        v->setContentsMargins(0, 4, 0, 0);
        picker = new QComboBox;
        picker->setObjectName(name);
        picker->setToolTip(tr("The skill this shows: the main skill or a skill ticked \"Full DPS\" on the Skills tab"));
        picker->hide();
        v->addWidget(picker);
        v->addWidget(page, 1);
        return wrap;
    };
    resultTabs->addTab(withSkillPicker(withSheetTabs(withSearch(sheet_, tr("Search stats and sources (e.g. Spell Damage, Helmet)")), sheet_, areaPage_ = new AreaPage), sheetSkill_,
                                       "sheetSkill"),
                       tr("Sheet"));
    connect(resultTabs->findChild<QTabBar*>("sheetParts"), &QTabBar::currentChanged, this, &MainWindow::showSkillPickers);
    resultTabs->addTab(withSkillPicker(withSearch(calcs_, tr("Search the calculation")), calcsSkill_, "calcsSkill"), tr("Calcs"));
    for (QComboBox* picker : {sheetSkill_, calcsSkill_, dpsSkill_})
        connect(picker, &QComboBox::currentIndexChanged, this, [this, picker](int index) {
            if (updating_ || index < 0) return;
            for (QComboBox* other : {sheetSkill_, calcsSkill_, dpsSkill_}) {
                if (other == picker) continue;
                const QSignalBlocker block(other);
                other->setCurrentIndex(index);
            }
            showSkillDetails();
        });
    lang::loadGameText(dataDir_);   // before the Netherrealm tab lists its maps
    addAnalysisTabs(resultTabs);
    // The Sheet and Calcs are slow to fill, so each is filled only while it is open.
    connect(resultTabs, &QTabWidget::currentChanged, this, &MainWindow::showOpenResults);

    // Like Path of Building: results in a narrow panel on the left, the editors take the rest. The
    // divider position is remembered between runs.
    auto* splitter = new QSplitter;
    splitter->addWidget(withLoadouts(resultTabs));
    splitter->addWidget(editTabs);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    resultTabs->setMinimumWidth(300);
    splitter->setSizes({420, 1000});
    if (const QByteArray state = QSettings().value("splitter").toByteArray(); !state.isEmpty()) splitter->restoreState(state);
    connect(splitter, &QSplitter::splitterMoved, this, [splitter] { QSettings().setValue("splitter", splitter->saveState()); });
    setCentralWidget(splitter);

    if (dataDir_.isEmpty()) {
        output_->setHtml(tr("<h2>Game data not found</h2><p>Could not find <code>data/json</code> next to the program "
                         "or above the working directory.</p>"));
        return;
    }
    try {
        data_ = files.engine.get();
        craftData_ = files.editors.get();
        // Dev: TOB_ICON_DIR=<folder> reads the pictures there instead (a git worktree has none), as the Crafter self-check does.
        const QString icons = qEnvironmentVariable("TOB_ICON_DIR", QDir(seasons_.root).filePath("icons"));
        setSkillIconDir(icons);
        loadGameImages(dataDir_, icons);
        keywords::load(dataDir_, gameNames(data_, craftData_, dataDir_));
    } catch (const std::exception& e) {
        dataError_ = QString::fromStdString(e.what());
        output_->setHtml("<h2>" + tr("Could not load game data") + "</h2><p>" + dataError_.toHtmlEscaped() + "</p>");
        return;
    }

    // The editors' "what if" DPS for tooltips and ranked lists: NaN when a variant cannot be worked out, as the main
    // recalculation shows "Calculation failed" instead of letting the error out (ranked lists run it on worker threads).
    const auto dpsOf = [this](const nlohmann::json& b) {
        try {
            return buildDps(data_, b);
        } catch (const std::exception&) {
            return std::numeric_limits<double>::quiet_NaN();
        }
    };
    skillsEditor_ = new SkillsEditor(data_.skills, data_.traits);
    skillsEditor_->setModuleAffixes(data_.moduleAffixes);
    skillsEditor_->setFocusInActive([this] { return state_->focusInActiveSlots; });
    skillsEditor_->setHeldTypes([this](const nlohmann::json& build) { return tob::heldTypes(data_, build); });
    skillsEditor_->setDpsFunction(dpsOf);
    gearEditor_ = new GearEditor(craftData_);
    gearEditor_->setDpsFunction(dpsOf);
    heroEditor_ = new HeroEditor(data_.traits, craftData_.crafting);
    heroEditor_->setSkills(data_.skills);
    heroEditor_->setDpsFunction(dpsOf);
    talentEditor_ = new TalentEditor(data_.boards, craftData_.prisms);
    talentEditor_->setDpsFunction(dpsOf);
    editTabs->addTab(withBanner(heroEditor_, GamePart::Hero), tr("Hero"));
    editTabs->addTab(withBanner(talentEditor_, GamePart::Talents), tr("Talents"));
    slateEditor_ = new SlateEditor(craftData_.slates);
    slateEditor_->setDpsFunction(dpsOf);
    editTabs->addTab(withBanner(slateEditor_, GamePart::Slates), tr("Slates"));
    pactEditor_ = new PactEditor(craftData_.pactspirits, craftData_.fates);
    pactEditor_->setDpsFunction(dpsOf);
    editTabs->addTab(withBanner(pactEditor_, GamePart::Pacts), tr("Pactspirits"));
    followerEditor_ = new FollowerEditor(craftData_.followers, data_.skills);
    followerEditor_->setDpsFunction(dpsOf);
    editTabs->addTab(followerEditor_, tr("Follower"));
    editTabs->addTab(withBanner(skillsEditor_, GamePart::Skills), tr("Skills"));
    editTabs->addTab(withBanner(gearEditor_, GamePart::Gear), tr("Gear"));
    configPage_->setDpsFunction(dpsOf);
    loadouts_->setDpsFunction(dpsOf);
    editTabs->addTab(configPage_, tr("Config"));
    addSummaryTab(editTabs, dpsOf);
    addNotesTab(resultTabs, editTabs);
    connect(skillsEditor_, &SkillsEditor::changed, this, [this] { buildEdited(); });
    // An item that replaces the main skill (Immolating World) changes slot 1.
    connect(gearEditor_, &GearEditor::changed, this, [this] {
        if (SkillsEditor::applyGrantedMain(build_, data_.skills)) skillsEditor_->setBuild(&build_);
        buildEdited();
    });
    guardSnapshots();
    setUpGameItems();
    connect(talentEditor_, &TalentEditor::changed, this, [this] { buildEdited(); });
    connect(slateEditor_, &SlateEditor::changed, this, [this] { buildEdited(); });
    connect(pactEditor_, &PactEditor::changed, this, [this] { buildEdited(); });
    connect(followerEditor_, &FollowerEditor::changed, this, [this] { buildEdited(); });
    connect(heroEditor_, &HeroEditor::changed, this, &MainWindow::heroChanged);

    // An autosave left by a run that ended with unsaved changes; read before the example build (loading it, a clean
    // build, removes the file).
    nlohmann::json autosave;
    if (QFile in(autosavePath()); in.open(QIODevice::ReadOnly))
        autosave = nlohmann::json::parse(in.readAll().toStdString(), nullptr, false);
    openStartBuild();

    // The first time a version opens, its patch notes come up once (not for the TOB_SHOT and TOB_UITEST dev hooks).
    if (QSettings().value("patchNotesSeen").toString() != TOB_VERSION && qEnvironmentVariableIsEmpty("TOB_SHOT") &&
        qEnvironmentVariableIsEmpty("TOB_UITEST")) {
        QSettings().setValue("patchNotesSeen", TOB_VERSION);
        QTimer::singleShot(0, this, [this] { showTextFile("PATCH_NOTES.txt", tr("Patch notes")); });
    }
    if (!resumeAfterUpdate() && autosave.is_object() && autosave.contains("build") && qEnvironmentVariableIsEmpty("TOB_SHOT") &&
        (qEnvironmentVariableIsEmpty("TOB_UITEST") || qEnvironmentVariableIsSet("TOB_UITEST_RECOVER")))
        QTimer::singleShot(0, this, [this, autosave] { offerRecovery(autosave); });
    startFeedback(autosave);
    startUpdateCheck();
}

void MainWindow::showTextFile(const QString& file, const QString& title) {
    // The package has the file next to the exe; a checkout keeps it in tools/release (the read-me as ALPHA_README.txt).
    QString path = QDir(QCoreApplication::applicationDirPath()).filePath(file);
    if (!QFileInfo::exists(path))
        path = QDir(seasons_.root).filePath(QString("../tools/release/") + (file == "README.txt" ? "ALPHA_README.txt" : file));
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QMessageBox::information(this, title, tr("%1 was not found next to TorchOfBuilding.exe.").arg(file));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(title + " - TorchOfBuilding " TOB_VERSION);
    auto* layout = new QVBoxLayout(&dialog);
    auto* text = new QPlainTextEdit(QString::fromUtf8(in.readAll()));
    text->setReadOnly(true);
    text->setLineWrapMode(QPlainTextEdit::NoWrap);
    text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));   // the notes line up in columns
    layout->addWidget(text);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.resize(820, 640);
    dialog.exec();
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (!closingForUpdate_ && !confirmDiscard()) {   // an update keeps unsaved changes in its resume file
        event->ignore();
        return;
    }
    event->accept();
    prefs::keepWindow(*this);
    feedback::markRunning(false);   // a clean exit: no crash report offered next time
    // A talent, Pactspirit or inventory slate hover's DPS work uses the game data.
    if (talentEditor_) talentEditor_->waitForDps();
    if (pactEditor_) pactEditor_->waitForDps();
    if (slateEditor_) slateEditor_->waitForDps();
    if (summary_) summary_->waitForDps();
    if (loadouts_) loadouts_->waitForJob();
    // A build saved on the way out is still uploading: quitting now would cut it off (two arrived in part, 2026-12).
    autosaveTimer_->stop();
    hide();
    feedback::finishUploads(2000);
    // Closing the window ends the app, whatever else is open (a closed app was once left running with no window,
    // 2026-10-31; Qt's quit-on-last-window did not fire).
    QCoreApplication::quit();
}

bool MainWindow::confirmDiscard() {
    if (!leaveVersion()) return false;   // a version looked at: the build that waits is the one asked about
    if (!dirty_) return true;
    const auto answer = QMessageBox::question(this, tr("Unsaved changes"), tr("Save the changes to this build first?"),
                                              QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (answer == QMessageBox::Save) return saveBuild();
    if (answer == QMessageBox::Discard) removeAutosave();
    return answer == QMessageBox::Discard;
}

// The app opens on a fresh new build (owner, 2026-11-10; it opened Mia's second Sage setup before), or on the last one
// opened or saved when Settings > General says so (owner, 2026-12-24).
// Dev: TOB_OPEN=<build.json> opens that build instead. The TOB_SHOT and TOB_UITEST hooks open Mia_Sage_2 (else the
// owner's Youga) unless TOB_OPEN says otherwise: their checks are written against a full build. TOB_UITEST_FRESH checks
// the plain start, so it opens as the app does.
QString MainWindow::startBuildPath() const {
    const QString openPath = qEnvironmentVariable("TOB_OPEN");
    const bool devHook = (!qEnvironmentVariableIsEmpty("TOB_SHOT") || !qEnvironmentVariableIsEmpty("TOB_UITEST")) &&
                         !qEnvironmentVariableIsSet("TOB_UITEST_FRESH");
    const QString example = QDir(seasons_.root).filePath("builds/Mia_Sage_2.json");
    const QString youga = QDir(seasons_.root).filePath("builds/youga_ultimate_one.json");
    if (!openPath.isEmpty() && QFileInfo::exists(openPath)) return openPath;
    if (devHook && QFileInfo::exists(example)) return example;
    if (devHook && QFileInfo::exists(youga)) return youga;
    if (const QString last = lastBuild(); !devHook && prefs::reopenLast() && !last.isEmpty()) return last;
    return devHook ? QString() : packageStartBuild();
}

void MainWindow::openStartBuild() {
    if (const QString path = startBuildPath(); !path.isEmpty()) {
        loadBuildPath(path);
        if (path == packageStartBuild()) setProperty("startBuild", QFileInfo(path).fileName());   // the window check reads it
    }
    if (!loaded_) newBuild();   // also when the last build could not be read
}

// A package can name the build it opens on (owner, 2026-11-20: a tester package opening on the Gale Slash build):
// data/start_build.txt holds a file name in data/builds (tools/release/package.ps1 -StartBuild writes it). The
// project's own data folder has none, so the app starts on a fresh build there.
QString MainWindow::packageStartBuild() const {
    QFile file(QDir(seasons_.root).filePath("start_build.txt"));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    const QString name = QString::fromUtf8(file.readAll()).trimmed();
    const QString path = QDir(seasons_.root).filePath("builds/" + name);
    return !name.isEmpty() && QFileInfo::exists(path) ? path : QString();
}

void MainWindow::newBuild() {
    if (!confirmDiscard()) return;
    nlohmann::json build = emptyBuild();
    build["season"] = seasons_.current;
    if (opensInItsSeason(build, {}, false, {})) return;
    buildPath_.clear();
    setBuild(std::move(build));
}

// The game's log: UE_game.log in the folder set in Settings (the game's install folder, or its Logs folder).
QString MainWindow::gameLogPath(bool ask) {
    QSettings settings;
    const QString found = gamefolder::logIn(settings.value("gameLogDir").toString());
    if (!found.isEmpty() || !ask) return found;
    return chooseGameFolder() ? gamefolder::logIn(settings.value("gameLogDir").toString()) : QString();
}

bool MainWindow::chooseGameFolder() {
    QSettings settings;
    const QString start = settings.value("gameLogDir", gamefolder::usual()).toString();
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Torchlight Infinite folder (or its Saved/Logs folder)"), start);
    if (dir.isEmpty()) return false;
    settings.setValue("gameLogDir", dir);
    const bool ok = !gameLogPath(false).isEmpty();
    if (!ok)
        QMessageBox::warning(this, tr("Game folder"),
                             tr("No UE_game.log in that folder or in its UE_game/TorchLight/Saved/Logs folder. Pick the game's "
                             "install folder, or the Logs folder itself."));
    return ok;
}

namespace {

struct GamePartInfo {
    const char* tab;
    const char* what;
};

} // namespace

// The parts in tab order: the Hero part goes before Skills, whose trait supports it places.
static const std::vector<std::pair<int, GamePartInfo>> kGameParts = {
    {3, {"Hero", QT_TRANSLATE_NOOP("MainWindow", "hero, trait picks and Hero Memories")}},
    {2, {"Talents", QT_TRANSLATE_NOOP("MainWindow", "character level and talent pages (with their Ethereal Prisms)")}},
    {5, {"Slates", QT_TRANSLATE_NOOP("MainWindow", "slates and their places on the board")}},
    {4, {"Pactspirits", QT_TRANSLATE_NOOP("MainWindow", "battle Pactspirits and their Fates")}},
    {1, {"Skills", QT_TRANSLATE_NOOP("MainWindow", "skills and supports")}},
    {0, {"Gear", QT_TRANSLATE_NOOP("MainWindow", "worn gear (the items it replaces stay in the inventory)")}},
};

// One section from the game's log. Each replaces only its own part of the build and lists only its own warnings.
MainWindow::PartImport MainWindow::importPart(GamePart part, const std::string& text) {
    PartImport r;
    const QString noCharacter = QT_TR_NOOP("Nothing for this part in the game's log. Log in to the character (the game rewrites the "
                                "log each time it starts), then import again.");
    QStringList done, notes, reminders;
    auto addNotes = [&notes](const std::vector<std::string>& list) {
        for (const auto& n : list) notes << wording::capital(QString::fromStdString(n));
    };

    if (part == GamePart::Gear) {
        const auto worn = gamelog::wornItems(text);
        if (worn.empty()) {
            // The game writes only so much of a character at a login, and not always the same parts: the owner's
            // log of 2026-11-08 kept the gear and left out the talents at four logins, then cut the gear
            // ("+bag+...") and kept the talents at all eight logins after the game was restarted: what it cuts stays
            // the same until the game restarts. At the next start the record stopped at "+functions+...", with no
            // "+bag" at all: any login record (GetPlayerData) without gear is a cut one.
            r.failure = text.find("GetPlayerData") != std::string::npos
                            ? QT_TR_NOOP("The game's log cut the gear (it writes only so much of a character, and what it leaves out "
                              "stays the same until the game restarts). Restart the game, log in and import again.")
                            : noCharacter;
            return r;
        }
        if (craftData_.itemIds.is_null()) {
            r.failure = QT_TR_NOOP("data/json/item_ids.json is missing (made by the scraper's `ids` command).");
            return r;
        }
        std::vector<std::pair<std::string, nlohmann::json>> items;
        std::vector<int> energy;
        for (const auto& imported : gamelog::importGear(worn, craftData_, craftData_.itemIds)) {
            if (!imported.craft.is_null()) {
                items.push_back({imported.slot, imported.craft});
                energy.push_back(imported.energy);
            }
            addNotes(imported.notes);
        }
        done << tr("%1 of %2 worn items (equipped; the items they replace stay in the inventory)")
                    .arg(gearEditor_->importItems(items, energy)).arg(worn.size());
    } else if (part == GamePart::Slates) {
        std::vector<std::string> slateNotes;
        nlohmann::json build = loaded_ ? build_ : emptyBuild();
        const nlohmann::json slates =
            gamelog::importSlates(text, data_.boards, craftData_.itemIds, craftData_.slates, build.value("slates", nlohmann::json::array()), slateNotes);
        addNotes(slateNotes);
        if (slates.empty()) {
            r.failure = notes.isEmpty() ? noCharacter : QT_TR_NOOP("No slate read");
            r.detail = notes.join("; ");
            return r;
        }
        build["slates"] = gamelog::keepSlates(build.value("slates", nlohmann::json::array()), slates);
        setBuild(build, true);   // the Slates tab fills in what Sparks of Moth Fire and the like copy
        done << tr("%1 slates").arg(slates.size());
    } else if (part == GamePart::Pacts) {
        // The game's Pactspirit ids are not on tlidb: the owner's table names them.
        nlohmann::json servants;
        if (const QString owner = QDir(dataDir_).filePath("json/pactspirit_ids_owner.json"); QFileInfo::exists(owner))
            servants = readJsonFile(owner).value("servants", nlohmann::json::object());
        std::vector<std::string> pactNotes;
        const nlohmann::json pacts = gamelog::importPacts(text, craftData_.itemIds, craftData_.fates, servants, pactNotes);
        int found = 0;
        for (const auto& p : pacts) found += p.is_object() ? 1 : 0;
        addNotes(pactNotes);
        if (found == 0) {
            r.failure = notes.isEmpty() ? noCharacter : QT_TR_NOOP("No battle Pactspirit read");
            r.detail = notes.join("; ");
            return r;
        }
        nlohmann::json build = loaded_ ? build_ : emptyBuild();
        addNotes(gamelog::applyPacts(build, pacts));
        PactEditor::writeLines(build, craftData_.pactspirits, craftData_.fates);
        setBuild(build, true);
        done << tr("%1 battle Pactspirits with their Fates").arg(found);
        // The pact notes say when the log cut the page (owner, 2026-10-28, replacing the standing reminder).
    } else {
        const gamelog::Character all = gamelog::importCharacter(text, data_.skills, data_.boards, data_.traits,
                                                                craftData_.itemIds, craftData_.prisms,
                                                                craftData_.crafting.value("memory_revival", nlohmann::json::array()));
        // Only this section's parts go into the build.
        gamelog::Character only;
        if (part == GamePart::Skills) {
            only.skills = all.skills;
            // A Sage's Scent Bottle Ingredients sit on the bottle's skill slot, so they come in with the skills too
            // (the Hero part runs first, before an import of both has the skill).
            only.ingredients = all.ingredients;
            addNotes(all.skillNotes);
            if (all.skills.is_object()) done << tr("skills");
            for (const auto& [slot, names] : only.ingredients)
                if (!names.empty() && all.skills.is_object()) done << tr("%1 Scent Bottle Ingredients").arg(names.size());
            // Tiers, rolls and a medium's bonus come from the log; the skill notes name what was not read (owner,
            // 2026-10-28, replacing the standing reminder).
        } else if (part == GamePart::Talents) {
            only.talents = all.talents;
            only.level = all.level;
            addNotes(all.talentNotes);
            if (all.level > 0) done << tr("level %1").arg(all.level);
            if (all.talents.is_array()) done << tr("%1 talent pages").arg(all.talents.size());
            // The log lists only a page's first 30 talents; the talent notes name a cut page's doubtful cells, and only
            // when points are missing (owner, 2026-10-28, replacing the standing reminder).
        } else {
            only.hero = all.hero;
            only.traits = all.traits;
            only.memoryLevels = all.memoryLevels;
            only.memories = all.memories;
            only.baseMemory = all.baseMemory;
            // Ingredients for a bottle slot the build already has; the Skills part brings the rest.
            const nlohmann::json active = loaded_ && build_.contains("skills") && build_["skills"].is_object()
                                              ? build_["skills"].value("active", nlohmann::json::array())
                                              : nlohmann::json::array();
            for (const auto& [slot, names] : all.ingredients)
                if (active.is_array() && slot <= static_cast<int>(active.size()) && active[slot - 1].is_object())
                    only.ingredients[slot] = names;
            addNotes(all.heroNotes);
            if (all.traits.is_object()) done << tr("hero and traits");
            int memories = all.baseMemory.contains("memory") ? 1 : 0;
            for (const auto& m : all.memories) memories += m.is_object() ? 1 : 0;
            if (memories > 0) done << tr("%1 Hero Memories").arg(memories);
            for (const auto& [slot, names] : only.ingredients)
                if (!names.empty()) done << tr("%1 Scent Bottle Ingredients").arg(names.size());
        }
        if (done.isEmpty()) {
            r.failure = noCharacter;
            return r;
        }
        // The editors are reloaded with the build. The Hero tab writes the trait nodes and memory lines on loading,
        // and a trait's Clockwork Core is then placed.
        nlohmann::json build = loaded_ ? build_ : emptyBuild();
        const long long firstNew = tob::nextItemId(build, "memory_inventory");
        addNotes(gamelog::applyCharacter(build, only));
        setBuild(build, true);
        if (part == GamePart::Hero) {
            heroEditor_->refreshMemoryLines();
            heroEditor_->dropCopies(firstNew);
        }
        if (SkillsEditor::applyTraitSupports(build_, data_.skills, data_.traits)) {
            skillsEditor_->setBuild(&build_);
            recalculate();
        }
    }
    committed_ = build_;   // what the tabs wrote after loading is part of the import
    r.done = done;
    r.checks = reminders;
    for (const QString& n : notes) r.checks << n;
    return r;
}

// "Import from game...": a box per tab (remembered between runs), the game folder, and one Import for all ticked
// parts. The ticked parts are one undo step. Testers missed the checks in a plain message: with anything to check the
// summary is a warning with the checks in bold amber ("check this again", not an error: owner, 2026-12-04), and they
// stay on each tab in a banner, the tab's title marked, until dismissed.
void MainWindow::openGameImport() {
    const QString title = tr("Import from game");
    // Without the data every part would fail with a reason of its own that says nothing (a player's report, 2026-12-29).
    if (!gearEditor_) {
        QMessageBox::warning(this, title, tr("Could not load game data") + "\n\n" + dataError_);
        return;
    }
    if (parked_) return sayReadOnly();
    QDialog dialog(this);
    dialog.setWindowTitle(title);
    auto* layout = new QVBoxLayout(&dialog);
    auto* intro = new QLabel(tr("Reads your character from the game's log: log in to the character first (the game writes "
                             "it to the log at login and rewrites the log each time it starts). Each ticked part replaces "
                             "that tab's part of the build."));
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto* folderRow = new QHBoxLayout;
    auto* logLabel = new QLabel;
    logLabel->setWordWrap(true);
    auto* folder = new QPushButton(tr("Game folder..."));   // only until it is set: then it is in Settings
    auto showLog = [this, logLabel, folder] {
        const QString path = gameLogPath(false);
        folder->setVisible(path.isEmpty());
        logLabel->setText(path.isEmpty() ? "<span style='color:" + theme::css(theme::current().error) + "'>" + tr("Game folder not set.") + "</span>"
                                         : tr("Log: ") + buildfiles::shown(path).toHtmlEscaped());
    };
    folderRow->addWidget(logLabel, 1);
    folder->setToolTip(tr("Where Torchlight Infinite is installed (or its Saved\\Logs folder, with UE_game.log)"));
    connect(folder, &QPushButton::clicked, &dialog, [this, showLog] {
        chooseGameFolder();
        showLog();
    });
    folderRow->addWidget(folder, 0, Qt::AlignTop);
    layout->addLayout(folderRow);
    showLog();

    auto* box = new QGroupBox(tr("Import"));
    auto* boxes = new QVBoxLayout(box);
    QSettings settings;
    const QStringList saved = settings.value("gameImportParts").toStringList();
    std::vector<std::pair<GamePart, QCheckBox*>> checks;
    for (const auto& [id, info] : kGameParts) {
        auto* check = new QCheckBox(QString("%1 - %2").arg(tr(info.tab), tr(info.what)));
        check->setChecked(saved.isEmpty() || saved.contains(info.tab));
        boxes->addWidget(check);
        checks.push_back({static_cast<GamePart>(id), check});
    }
    auto* allRow = new QHBoxLayout;
    auto* all = new QPushButton(tr("Tick all"));
    auto* none = new QPushButton(tr("Untick all"));
    allRow->addWidget(all);
    allRow->addWidget(none);
    allRow->addStretch(1);
    boxes->addLayout(allRow);
    layout->addWidget(box);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QPushButton* importButton = buttons->button(QDialogButtonBox::Ok);
    importButton->setText(tr("Import"));
    auto updateButton = [&checks, importButton] {
        importButton->setEnabled(std::ranges::any_of(checks, [](const auto& c) { return c.second->isChecked(); }));
    };
    for (const auto& c : checks) connect(c.second, &QCheckBox::toggled, &dialog, updateButton);
    connect(all, &QPushButton::clicked, &dialog, [&checks] { for (const auto& c : checks) c.second->setChecked(true); });
    connect(none, &QPushButton::clicked, &dialog, [&checks] { for (const auto& c : checks) c.second->setChecked(false); });
    updateButton();
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.resize(560, layout->totalHeightForWidth(560));   // the intro takes more lines in some languages
    if (dialog.exec() != QDialog::Accepted) return;

    QStringList ticked;
    std::vector<GamePart> parts;
    for (std::size_t i = 0; i < checks.size(); ++i)
        if (checks[i].second->isChecked()) {
            parts.push_back(checks[i].first);
            ticked << kGameParts[i].second.tab;
        }
    settings.setValue("gameImportParts", ticked);

    const QString path = gameLogPath(true);
    if (path.isEmpty()) return;
    QFile file(path);   // the game keeps the log open; reading alongside it is fine
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, title, tr("Cannot read %1").arg(path));
        return;
    }
    // The game appends to its log across sessions; testers have had logs of 3 GB, which do not fit in memory twice
    // (alpha 9 crashed). Each part reads the latest login, near the end, so only the last 256 MB is read, from the
    // first full line, straight into one string.
    constexpr qint64 kMaxLogBytes = 256LL << 20;
    const qint64 size = file.size();
    const qint64 start = std::max<qint64>(0, size - kMaxLogBytes);
    std::string text;
    if (!file.seek(start)) {
        QMessageBox::warning(this, title, tr("Cannot read %1").arg(path));
        return;
    }
    text.resize(static_cast<std::size_t>(size - start));
    const qint64 got = file.read(text.data(), size - start);
    text.resize(static_cast<std::size_t>(std::max<qint64>(0, got)));
    if (start > 0) text.erase(0, std::min(text.size(), text.find('\n') + 1));
    text.erase(0, gamelog::lastCharacterStart(text));   // the last character only

    commitEdit();   // an edit still waiting for the pause is its own step
    const nlohmann::json before = committed_;
    const std::size_t undoSize = undo_.size();
    QString imported, failed, checkList;
    QStringList importNotes;   // what could not be read, for an opted-in upload
    int checkCount = 0;
    for (GamePart part : parts) {
        const auto info = std::ranges::find_if(kGameParts, [part](const auto& p) { return p.first == static_cast<int>(part); });
        const QString tab = info->second.tab, shownTab = tr(info->second.tab);   // an upload's notes stay English
        // A log the importer does not expect (another folder's, an old one) must not take the app down: that part is
        // left out with the reason.
        PartImport r;
        try {
            r = importPart(part, text);
        } catch (const std::exception& e) {
            r = {};
            r.failure = QT_TR_NOOP("Could not read this part of the log. Check the game folder.");
            r.detail = e.what();
        } catch (...) {
            r = {};
            r.failure = QT_TR_NOOP("Could not read this part of the log. Check the game folder.");
        }
        if (r.done.isEmpty()) {
            const QString detail = r.detail.isEmpty() ? QString() : ": " + r.detail;
            failed += "<li><b>" + shownTab + ":</b> " + (tr(r.failure.toUtf8()) + detail).toHtmlEscaped() + "</li>";
            importNotes << tab + ": " + r.failure + detail;
            continue;
        }
        for (const QString& c : r.checks) importNotes << tab + ": " + c;
        imported += "<li><b>" + shownTab + ":</b> " + r.done.join(", ").toHtmlEscaped() + "</li>";
        showImportBanner(part, r.checks);
        for (const QString& c : r.checks) checkList += "<li>" + shownTab + ": " + c.toHtmlEscaped() + "</li>";
        checkCount += static_cast<int>(r.checks.size());
    }
    // All the ticked parts are one undo step.
    if (before != committed_) {
        undo_.resize(undoSize);
        undo_.push_back(before);
        redo_.clear();
        setDirty(true);
    }
    updateHistoryActions();
    if (!imported.isEmpty()) shareCurrentBuild(importNotes, &text);

    QString message;
    if (checkCount > 0)
        message += QString("<p style='color:%3; font-size:large'><b>%1</b></p><ul style='color:%3'><b>%2</b></ul>")
                       .arg(checkCount == 1 ? tr("Check the import before trusting the DPS (1 item):")
                                            : tr("Check the import before trusting the DPS (%1 items):").arg(checkCount),
                            checkList, checkcolour::name());
    if (!imported.isEmpty()) message += tr("<p>Imported:</p><ul>") + imported + "</ul>";
    if (!failed.isEmpty()) message += tr("<p>Not imported:</p><ul>") + failed + "</ul>";
    if (start > 0)
        message += tr("<p>The game's log is %1 GB; only its last 256 MB (the latest logins) was read. If a part is "
                           "missing, log in again and import, or delete UE_game.log while the game is closed.</p>")
                       .arg(static_cast<double>(size) / (1LL << 30), 0, 'f', 1);
    if (checkCount > 0) message += tr("<p>The checks stay on their tabs, and the tabs' names in amber, until you dismiss them.</p>");
    QMessageBox result(checkCount > 0 || imported.isEmpty() ? QMessageBox::Warning : QMessageBox::Information, title,
                       QString(), QMessageBox::Ok, this);
    result.setTextFormat(Qt::RichText);
    result.setText(message);
    if (checkCount > 0) result.button(QMessageBox::Ok)->setText(tr("I'll check them"));
    result.exec();
}

// The last import's checks on a tab, in amber, until dismissed; none hides the banner.
void MainWindow::showImportBanner(GamePart part, const QStringList& checks) {
    QLabel* banner = importBanners_[part];
    if (!banner) return;
    QString list;
    for (const QString& c : checks) list += "<li>" + c.toHtmlEscaped() + "</li>";
    banner->setText("<b>" + tr("Check the import:") + "</b><ul style='margin:0'>" + list + "</ul>");
    banner->parentWidget()->setVisible(!checks.isEmpty());
    markImportTab(part, !checks.isEmpty());
}

void MainWindow::showImportChecks(const QString& tab, const QStringList& checks) {
    for (const auto& [id, info] : kGameParts)
        if (info.tab == tab) showImportBanner(static_cast<GamePart>(id), checks);
}

// The mark on a tab with import checks: an amber disc with a dark "!", readable on either theme's tab bar.
static QIcon importCheckIcon() {
    constexpr int kSize = 32;   // drawn large, shown at the tab bar's icon size
    QPixmap pixmap(kSize, kSize);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(checkcolour::colour());
    painter.drawEllipse(QRectF(2, 2, kSize - 4, kSize - 4));
    painter.setPen(QPen(QColor(32, 24, 4), 4.5, Qt::SolidLine, Qt::RoundCap));
    painter.drawLine(QPointF(kSize / 2.0, 8.5), QPointF(kSize / 2.0, 18.5));
    painter.drawPoint(QPointF(kSize / 2.0, 24.0));
    return QIcon(pixmap);
}

// A tab whose banner holds an import's checks has its name in amber and an amber "!" until the banner is dismissed or
// another build is opened (owner, 2026-12-04: a reminder that outlives the import's summary).
void MainWindow::markImportTab(GamePart part, bool on) {
    auto* tabs = findChild<QTabWidget*>("editTabs");
    const int i = tabs && importPages_[part] ? tabs->indexOf(importPages_[part]) : -1;
    if (i < 0) return;
    tabs->tabBar()->setTabTextColor(i, on ? checkcolour::colour() : QColor());
    tabs->setTabIcon(i, on ? importCheckIcon() : QIcon());
    tabs->setTabToolTip(i, on ? tr("The last import left checks on this tab: read them at the top, then Dismiss.") : QString());
}

// An editor with room above it for its import checks.
QWidget* MainWindow::withBanner(QWidget* editor, GamePart part) {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    // The last import's checks, until dismissed.
    auto* banner = new QFrame;
    // The banner keeps the check colour's own amber box in every theme; only its corners follow the App style.
    theme::onChange(banner, [banner] {
        banner->setStyleSheet(QString("QFrame { background: %1; border: 2px solid %2; border-radius: %4px; } "
                                      "QLabel { color: %3; border: none; background: transparent; }")
                                  .arg(checkcolour::kBannerBackground, checkcolour::kName, checkcolour::kBannerText)
                                  .arg(theme::radiusSmall()));
    });
    auto* bannerRow = new QHBoxLayout(banner);
    bannerRow->setContentsMargins(8, 6, 8, 6);
    auto* text = new QLabel;
    text->setWordWrap(true);
    text->setTextFormat(Qt::RichText);
    bannerRow->addWidget(text, 1);
    auto* dismiss = new QPushButton(tr("Dismiss"));
    dismiss->setObjectName("importDismiss");   // for the window check
    connect(dismiss, &QPushButton::clicked, this, [this, banner, part] {
        banner->hide();
        markImportTab(part, false);
    });
    bannerRow->addWidget(dismiss, 0, Qt::AlignTop);
    banner->hide();
    importBanners_[part] = text;
    importPages_[part] = page;
    auto* bannerHolder = new QHBoxLayout;
    bannerHolder->setContentsMargins(6, 6, 6, 0);
    bannerHolder->addWidget(banner);
    layout->addLayout(bannerHolder);
    // The Gear tab is the tallest: with a bigger interface it scrolls on a screen too short for it (sizeNeeded).
    if (part == GamePart::Gear && prefs::runningScale() > 100) {
        auto* scroll = new QScrollArea;
        scroll->setWidget(editor);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        layout->addWidget(scroll, 1);
    } else {
        layout->addWidget(editor, 1);
    }
    return page;
}

void MainWindow::loadBuildPath(const QString& path) {
    nlohmann::json build;
    try {
        build = readJsonFile(path);
    } catch (const std::exception& e) {
        QMessageBox::warning(this, tr("Open build"), tr("Could not read the build file:\n") + QString::fromUtf8(e.what()));
        return;
    }
    if (buildfiles::isBackup(path)) {   // a build of its own: Save must not write into the backups
        if (opensInItsSeason(build, {}, true, tr("Opened a backup as an unsaved build: Save asks where to put it"))) return;
        buildPath_.clear();
        setBuild(std::move(build));
        setDirty(true);
        statusBar()->showMessage(tr("Opened a backup as an unsaved build: Save asks where to put it"), 15000);
        return;
    }
    if (opensInItsSeason(build, path, false, {})) return addRecent(path);
    buildPath_ = path;
    setBuild(std::move(build));
    addRecent(path);
}

nlohmann::json MainWindow::sharedNow() { return sharedBuild(data_, craftData_, dataDir_, names().withIds(build_)); }

const nameids::Names& MainWindow::names() {
    if (!names_) {
        const shareids::IdIndex index(data_, craftData_.itemIds, ownerTable(dataDir_, "pactspirit_ids_owner.json").value("servants", nlohmann::json::object()), craftData_.fates);
        names_ = std::make_unique<nameids::Names>(index.nameTable(), ownerTable(dataDir_, "known_names.json"), season_);
    }
    return *names_;
}

void MainWindow::updateNames(nlohmann::json& build) {
    QStringList renamed;
    for (const auto& [before, now] : names().update(build)) renamed << QString::fromStdString(before + " \u2192 " + now);
    if (renamed.isEmpty()) return;
    // After what opening the build says itself.
    QTimer::singleShot(0, this, [this, text = renamed.join(", ")] { statusBar()->showMessage(tr("Renamed in the game since this build was saved: %1").arg(text), 15000); });
}

bool MainWindow::saveBuild() {
    if (buildPath_.isEmpty()) return saveBuildAs();
    const QByteArray text = QByteArray::fromStdString(fileBuild().dump(1) + '\n');
    const bool backedUp = buildfiles::backUp(buildPath_, text, prefs::backups());
    if (QString why; !buildfiles::write(buildPath_, text, &why)) {
        QMessageBox::warning(this, tr("Save build"), tr("Could not write %1:\n%2\n\nThe file is as it was, and your changes are still open here.")
                                                         .arg(buildfiles::shown(buildPath_), why));
        return false;
    }
    if (!backedUp) statusBar()->showMessage(tr("Saved, but the version before it could not be kept as a backup"), 15000);
    saved_ = build_;
    savedVersions_ = versions_;
    setDirty(false);
    addRecent(buildPath_);
    shareCurrentBuild();   // only when the player opted in
    return true;
}

void MainWindow::setBuild(nlohmann::json build, bool keepHistory) {
    if (nlohmann::json own = tob::takeVersions(build); !keepHistory) savedVersions_ = versions_ = std::move(own);
    if (!keepHistory) showSeasonBar(build);
    updateNames(build);
    fillNullEntries(build);   // another tool's empty slots: the tabs read every entry as an object
    if (keepHistory && parked_ && !onlyLooksAt(build)) return sayReadOnly();
    if (keepHistory) commitEdit();   // an edit still waiting for the pause is its own step
    // A new or opened build: the last import's checks no longer apply.
    if (!keepHistory)
        for (auto& [part, banner] : importBanners_)
            if (banner) {
                banner->parentWidget()->hide();
                markImportTab(part, false);
            }
    const nlohmann::json before = committed_;
    applyBuild(std::move(build));
    if (keepHistory) {
        if (before != committed_) {
            undo_.push_back(before);
            redo_.clear();
        }
    } else {
        undo_.clear();
        redo_.clear();
        saved_ = build_;
        setDirty(false);
        showVersions();
        if (auto* tabs = findChild<QTabWidget*>("editTabs"); tabs && summary_) tabs->setCurrentWidget(summary_);   // a build opens on its Summary
    }
    updateHistoryActions();
}

namespace {

// The parts of a build (its top-level keys) a change of which leaves an editing tab as it is, so Undo and Redo need not
// reload it (2026-12-22: every tab reloaded on each step, 0.14-0.34 s with the window frozen). Written as what a tab does
// not show: a part on no list reloads every tab. The window check's "reload" area compares each tab with a full reload.
using Parts = std::set<std::string>;
Parts join(std::initializer_list<Parts> lists) {
    Parts all;
    for (const Parts& l : lists) all.insert(l.begin(), l.end());
    return all;
}
const Parts kNoTab = {"config", "notes", "dummy_tests", "loadouts", "_comment", "reported"};
const Parts kCustomLines = {"extra_lines"};
const Parts kGearParts = {"items", "equipped", "inventory"};
const Parts kMemoryParts = {"hero_memories", "memory_equipped", "memory_inventory"};
const Parts kHeroParts = {"hero", "traits"};
const Parts kTalentParts = {"talents", "prism_inventory", "inverse_inventory", "character_level"};
const Parts kOthers = {"slates", "pactspirits", "follower"};

const Parts kHeroIgnores = join({kNoTab, kCustomLines, kGearParts, kTalentParts, kOthers});   // shows the Elixirs in "skills"
const Parts kTalentsIgnore = join({kNoTab, kCustomLines, kGearParts, kMemoryParts, kOthers, {"skills"}});   // reads the traits
const Parts kSkillsIgnore = join({kNoTab, kCustomLines, kMemoryParts, kTalentParts, kOthers});   // reads the traits and the worn items
const Parts kGearIgnores = join({kNoTab, kMemoryParts, kHeroParts, kTalentParts, kOthers, {"skills"}});
// The Slates, Pactspirits and Follower tabs show their own part alone.
Parts allBut(const char* own) {
    Parts all = join({kNoTab, kCustomLines, kGearParts, kMemoryParts, kHeroParts, kTalentParts, kOthers, {"skills"}});
    all.erase(own);
    return all;
}
const Parts kSlatesIgnore = allBut("slates"), kPactsIgnore = allBut("pactspirits"), kFollowerIgnores = allBut("follower");

// Makes `build` the same as `target` by writing only the parts that differ, and names them; the others stay where they are.
Parts writeDifferences(nlohmann::json& build, nlohmann::json target) {
    Parts changed;
    if (!build.is_object() || !target.is_object()) {
        build = std::move(target);
        return {"(the whole build)"};   // on no list
    }
    for (auto it = build.begin(); it != build.end();)
        if (target.contains(it.key())) ++it;
        else {
            changed.insert(it.key());
            it = build.erase(it);
        }
    for (auto it = target.begin(); it != target.end(); ++it) {
        const auto mine = build.find(it.key());
        if (mine != build.end() && *mine == it.value()) continue;
        changed.insert(it.key());
        build[it.key()] = std::move(it.value());
    }
    return changed;
}

} // namespace

// The build shown, in every tab. `step`: an Undo or Redo of the build open now, which reloads only the tabs that show
// something it changed, and each tab keeps what is selected in it.
void MainWindow::applyBuild(nlohmann::json build, bool step) {
    recalcTimer_->stop();
    Parts changed;
    if (step) changed = writeDifferences(build_, std::move(build));
    else build_ = std::move(build);
    auto reloads = [&](const Parts& ignores) {
        return !step || !std::ranges::all_of(changed, [&](const std::string& part) { return ignores.contains(part); });
    };
    loaded_ = true;
    // What the tabs write while loading (trait nodes, memory lines) is part of the build, not an edit.
    const bool wasUpdating = updating_;
    updating_ = true;
    if (heroEditor_ && reloads(kHeroIgnores)) heroEditor_->setBuild(&build_);
    if (talentEditor_ && reloads(kTalentsIgnore)) talentEditor_->setBuild(&build_);
    if (slateEditor_ && reloads(kSlatesIgnore)) slateEditor_->setBuild(&build_, step);
    if (pactEditor_ && reloads(kPactsIgnore)) pactEditor_->setBuild(&build_);
    else if (pactEditor_) pactEditor_->buildChanged();
    if (followerEditor_ && reloads(kFollowerIgnores)) followerEditor_->setBuild(&build_, step);
    if (skillsEditor_ && reloads(kSkillsIgnore)) skillsEditor_->setBuild(&build_, step);
    if (gearEditor_ && reloads(kGearIgnores)) gearEditor_->setBuild(&build_, step);
    // The Gear tab mirrors the worn items to "items" on loading; an item that replaces the main skill then fills slot 1.
    if (skillsEditor_ && SkillsEditor::applyGrantedMain(build_, data_.skills)) skillsEditor_->setBuild(&build_, step);
    if (upgrades_) upgrades_->setBuild(&build_);
    if (notes_) notes_->setBuild(&build_, step);
    updating_ = wasUpdating;
    if (step && !autoDps_) {   // Undo and Redo are edits; another build is worked out as it opens
        showStale(true);
        if (configPage_) configPage_->showBuild();
        if (summary_) summary_->setBuild(&build_);
    } else {
        recalculate();
    }
    committed_ = build_;
}

void MainWindow::commitEdit() {
    if (!loaded_ || build_ == committed_) return;
    if (parked_ && !onlyLooksAt(build_)) return takeBackEdit();
    constexpr std::size_t kSteps = 100;
    undo_.push_back(std::move(committed_));
    if (undo_.size() > kSteps) undo_.erase(undo_.begin());
    redo_.clear();
    committed_ = build_;
    updateHistoryActions();
}

void MainWindow::undoRedo(bool redo) {
    if (!loaded_) return;
    commitEdit();   // the change still waiting for the pause is the one undone
    std::vector<nlohmann::json>& from = redo ? redo_ : undo_;
    std::vector<nlohmann::json>& to = redo ? undo_ : redo_;
    if (from.empty()) return;
    to.push_back(committed_);
    nlohmann::json target = std::move(from.back());
    from.pop_back();
    applyBuild(std::move(target), true);
    if (upgrades_) upgrades_->buildChanged();
    setDirty(changedSinceSave());
    updateHistoryActions();
}

void MainWindow::updateHistoryActions() {
    if (undoAction_) undoAction_->setEnabled(!undo_.empty() || (loaded_ && build_ != committed_));
    if (redoAction_) redoAction_->setEnabled(!redo_.empty());
}

void MainWindow::writeAutosave() {
    if (!loaded_) return;
    const nlohmann::json build = unsavedBuild();
    if (build.is_null()) return;
    const QString path = autosavePath();
    QDir().mkpath(QFileInfo(path).path());
    const nlohmann::json out = {{"path", currentPath().toStdString()},
                                {"time", QDateTime::currentDateTime().toString(Qt::ISODate).toStdString()},
                                {"build", build}};
    buildfiles::write(path, QByteArray::fromStdString(out.dump()));
}

void MainWindow::removeAutosave() { QFile::remove(autosavePath()); }

// The last run ended with unsaved changes (it crashed or was killed): offer them back.
void MainWindow::offerRecovery(const nlohmann::json& autosave) {
    const QString path = QString::fromStdString(autosave.value("path", ""));
    const QString name = path.isEmpty() ? tr("an unsaved build") : QFileInfo(path).fileName();
    const QDateTime time = QDateTime::fromString(QString::fromStdString(autosave.value("time", "")), Qt::ISODate);
    // Dev: TOB_UITEST_RECOVER answers yes, for the UI test.
    const auto answer = qEnvironmentVariableIsSet("TOB_UITEST_RECOVER") ? QMessageBox::Yes : QMessageBox::question(
        this, tr("Recover unsaved changes"),
        tr("TorchOfBuilding closed with unsaved changes to %1 (autosaved %2).\n\nRecover them?")
            .arg(name, time.isValid() ? QLocale().toString(time, QLocale::ShortFormat) : tr("earlier")),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (answer != QMessageBox::Yes) return;   // opening the start build (a clean one) already removed the file
    if (opensInItsSeason(autosave["build"], path, true, {})) return;
    buildPath_ = path;
    setBuild(autosave["build"]);
    setDirty(true);
    writeAutosave();
}

void MainWindow::setDirty(bool dirty) {
    dirty_ = dirty;
    if (!dirty && !parked_) removeAutosave();   // a build that waits keeps its own
    setWindowTitle(documentName() + (dirty ? " *" : "") + " - TorchOfBuilding " TOB_VERSION);
}

// Skill and gear edits can add or remove conditions, so they also rebuild the config panel. Config
// edits only recalculate, so the box being edited keeps its focus.
// Trait changes can add or remove supports a trait grants (Clockwork Core), and Prophecy of Revelation changes the 4th
// talent page's talents.
void MainWindow::heroChanged() {
    if (SkillsEditor::applyTraitSupports(build_, data_.skills, data_.traits)) skillsEditor_->setBuild(&build_);
    talentEditor_->traitsChanged();
    buildEdited();
}

void MainWindow::buildEdited() {
    if (updating_) return;
    setDirty(true);
    if (upgrades_) upgrades_->buildChanged();
    if (pactEditor_) pactEditor_->buildChanged();
    startRecalcTimer(lastInputClicked_ && lastInputClicked_());
    if (undoAction_) undoAction_->setEnabled(true);
}

// The recalculation of the edit just made: right after a click (the edit is then done), once the tab has drawn it; 300 ms
// after the last one while typing or dragging a slider. On a build slow to work out, clicks made right after one another wait too, so they are
// worked out once and not queued behind each other.
void MainWindow::startRecalcTimer(bool clicked) {
    constexpr int kPauseMs = 300, kSlowMs = 150, kDrawnMs = 16;
    const bool busy = recalcMs_ > kSlowMs && sinceRecalc_.isValid() && sinceRecalc_.elapsed() < kPauseMs;
    recalcTimer_->start(clicked && !busy ? kDrawnMs : kPauseMs);
}

// The Config tab after a recalculation: what it read, and what it read each as. Keeps the rows when the same ones show,
// so a box being edited keeps its focus.
void MainWindow::rebuildConfigPanel() {
    if (configPage_) configPage_->refresh(*state_, configReads_, configValues_);
}

bool MainWindow::recalculationWaits() const { return recalcTimer_->isActive(); }

// The edit waiting for the pause, recalculated now (the timer's work).
void MainWindow::recalculatePending() {
    if (parked_ && QApplication::activeModalWidget()) return recalcTimer_->start();   // an edit taken back reloads the tabs: not under an open window of theirs
    if (autoDps_) return updateResults();
    recalcTimer_->stop();
    commitEdit();
    showStale(true);
    if (summary_) summary_->setBuild(&build_);
}

void MainWindow::updateResults() {
    recalcTimer_->stop();
    commitEdit();
    QElapsedTimer clock;
    clock.start();
    recalculate();
    recalcMs_ = clock.elapsed();
    sinceRecalc_.start();
}

void MainWindow::recalculate() {
    if (!loaded_) return;
    showStale(false);
    configReads_.clear();
    configValues_.clear();
    {
        const ConfigReadLog log(configReads_, &configValues_);
        calculateBuild();
    }
    rebuildConfigPanel();
    if (loadouts_) loadouts_->setBuild(build_);
    if (summary_) summary_->setBuild(&build_);
}

QWidget* MainWindow::withLoadouts(QWidget* results) {
    loadouts_ = new LoadoutBar;
    loadouts_->setObjectName("loadoutBar");
    connect(loadouts_, &LoadoutBar::wantsBuild, this, [this] {
        commitEdit();   // an edit still waiting for its pause is its own Undo step
        loadouts_->setBuild(build_);
    });
    connect(loadouts_, &LoadoutBar::changeRequested, this, &MainWindow::applyLoadoutChange);
    connect(loadouts_, &LoadoutBar::versionPicked, this, &MainWindow::viewVersion);
    connect(loadouts_, &LoadoutBar::copyVersionAsked, this, &MainWindow::copyVersion);
    connect(loadouts_, &LoadoutBar::saveVersionAsked, this, &MainWindow::saveVersionFile);
    connect(loadouts_, &LoadoutBar::compareVersionAsked, this, [this] {
        openVersionHistory();
        if (parked_ && versionHistory_) versionHistory_->compare(parked_->index);
    });
    connect(loadouts_, &LoadoutBar::ownPicked, this, [this](int i) {
        if (leaveVersion()) loadouts_->switchTo(i);
    });
    // Ctrl+Tab / Ctrl+Shift+Tab: the next or previous loadout; Ctrl+1 to Ctrl+9: that one.
    auto shortcut = [this](const QKeySequence& keys, std::function<void()> run) {
        auto* s = new QShortcut(keys, this);
        connect(s, &QShortcut::activated, this, std::move(run));
    };
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_Tab), [this] { loadouts_->cycle(1); });
    shortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Backtab), [this] { loadouts_->cycle(-1); });
    for (int i = 0; i < 9; ++i)
        shortcut(QKeySequence(QKeyCombination(Qt::ControlModifier, static_cast<Qt::Key>(Qt::Key_1 + i))), [this, i] {
            loadouts_->goTo(i);
        });
    auto* wrap = new QWidget;
    auto* v = new QVBoxLayout(wrap);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    v->addWidget(loadouts_);
    v->addWidget(makeStaleBar());
    v->addWidget(results, 1);
    return wrap;
}

void MainWindow::applyLoadoutChange(const nlohmann::json& build) {
    if (!loaded_) return;
    setBuild(build, true);   // one Undo step
    if (upgrades_) upgrades_->buildChanged();
    setDirty(changedSinceSave());
}

void MainWindow::addNotesTab(QTabWidget* results, QTabWidget* edits) {
    notes_ = new NotesPage;
    notes_->setObjectName("notesPage");
    const int index = results->addTab(notes_, tr("Notes"));
    // Each editing tab's note is kept under its name ("hero", "pactspirits", ...): the tab's data, so a mark on its
    // title (an import's checks) never changes it.
    std::vector<std::pair<QString, QString>> titles;
    static constexpr const char* kKeys[] = {"summary", "hero", "talents", "slates", "pactspirits", "follower", "skills", "gear", "config"};
    for (int i = 0; i < edits->count() && i < static_cast<int>(std::size(kKeys)); ++i) {   // English in every language
        edits->tabBar()->setTabData(i, kKeys[i]);
        titles.emplace_back(kKeys[i], edits->tabText(i));
    }
    notes_->setTabTitles(std::move(titles));
    auto follow = [this, edits] {
        const int i = edits->currentIndex();
        if (i >= 0) notes_->setTab(edits->tabBar()->tabData(i).toString(), edits->tabText(i));
    };
    connect(edits, &QTabWidget::currentChanged, this, follow);
    follow();
    // The tab's title counts the editing tabs with notes, so a shared build's notes are seen from any tab.
    connect(notes_, &NotesPage::notedChanged, this, [this, results, index] {
        const int n = notes_->notedTabs();
        results->setTabText(index, n ? tr("Notes (%1)").arg(n) : tr("Notes"));
    });
    notesTimer_ = new QTimer(this);
    notesTimer_->setSingleShot(true);
    notesTimer_->setInterval(1000);   // typing is one Undo step once it pauses for a second
    connect(notesTimer_, &QTimer::timeout, this, &MainWindow::commitEdit);
    connect(notes_, &NotesPage::edited, this, [this] {
        if (!loaded_ || updating_) return;
        setDirty(true);
        notesTimer_->start();
        updateHistoryActions();
    });
    connect(notes_, &NotesPage::formatting, this, [this] {
        notesTimer_->stop();
        commitEdit();   // the typing before it is its own step
    });
    connect(notes_, &NotesPage::formatted, this, [this] {
        if (!loaded_ || build_ == committed_) return;
        setDirty(true);
        commitEdit();
    });
}

void MainWindow::addSummaryTab(QTabWidget* edits, const std::function<double(const nlohmann::json&)>& dps) {
    summary_ = new SummaryPage({heroEditor_, skillsEditor_, gearEditor_, talentEditor_, slateEditor_, pactEditor_, followerEditor_,
                                &data_.skills, &data_.boards});
    summary_->setObjectName("summaryPage");
    summary_->setDpsFunction(dps);
    edits->insertTab(0, summary_, tr("Summary"));
    edits->setCurrentIndex(0);
    connect(summary_, &SummaryPage::jump, this, [edits](const QString& tab) {
        for (int i = 0; i < edits->count(); ++i)
            if (edits->tabBar()->tabData(i).toString() == tab.toLower()) edits->setCurrentIndex(i);
    });
}

void MainWindow::addAnalysisTabs(QTabWidget* tabs) {
    upgrades_ = new UpgradesPage(data_, craftData_, [this](const std::string& kind, int index, int slot) {
        return skillsEditor_ ? skillsEditor_->supportOptions(kind, index, slot) : std::vector<nlohmann::json>();
    });
    upgrades_->setObjectName("upgradesPage");
    upgrades_->setItemCards([this](const nlohmann::json& item) { return gearEditor_ ? gearEditor_->cardForItem(item) : ItemCard{}; },
                            [this] { return gearEditor_ && gearEditor_->detailsView(); });
    if (buildlinks::enabled() && season_ == seasons_.current) {   // today's prices
        upgrades_->offerPrices();
        connect(upgrades_, &UpgradesPage::pricesWanted, this, [this] {
            buildlinks::fetchPrices(upgrades_, [this](bool, const std::map<int, double>& prices, const QString& error) { upgrades_->setPrices(prices, error); });
        });
    }
    connect(upgrades_, &UpgradesPage::applyRequested, this, &MainWindow::applyLoadoutChange);   // one Undo step
    tabs->addTab(upgrades_, tr("Upgrades"));
    dummy_ = new DummyPage;
    connect(dummy_, &DummyPage::advancedRequested, this, &MainWindow::openAdvancedDummy);
    dummy_->setObjectName("dummyPage");
    dummy_->beforeRun = [this] { ensureResults(); };
    tabs->addTab(dummy_, tr("Dummy"));
    netherrealm_ = new NetherrealmPage(data_, dataDir_);
    netherrealm_->setObjectName("netherrealmPage");
    tabs->addTab(netherrealm_, tr("Netherrealm"));
}

// The Advanced Dummy (owner, 2026-11-09): the Dummy tab's page with the start (Pre-buffed or Cold Start) and the timeline,
// in a window of its own that follows the build as the tab does.
void MainWindow::openAdvancedDummy() {
    if (!advancedDummy_) {
        auto* window = new QDialog(this);
        window->setWindowTitle(tr("Advanced Dummy"));
        window->setObjectName("advancedDummy");
        window->setModal(false);
        window->resize(760, 980);
        auto* layout = new QVBoxLayout(window);
        auto* scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        advancedDummy_ = new DummyPage(true);
        advancedDummy_->setObjectName("advancedDummyPage");
        advancedDummy_->beforeRun = [this] { ensureResults(); };
        scroll->setWidget(advancedDummy_);
        layout->addWidget(scroll);
        recalculate();   // fills it, as the tab
    }
    auto* window = qobject_cast<QDialog*>(advancedDummy_->window());
    if (window) {
        window->show();
        window->raise();
        window->activateWindow();
    }
}

// The damage types in the order the engine lists them, in the app's language.
static QStringList damageTypes() {
    return {MainWindow::tr("Physical"), MainWindow::tr("Fire"), MainWindow::tr("Cold"), MainWindow::tr("Lightning"), MainWindow::tr("Erosion")};
}

// What the engine names for the defences and the ailments (Defence.cpp, Ailments.cpp), in the app's language; others as they are.
static QString engineWord(const std::string& english) {
    static const char* const kWords[] = {
        QT_TRANSLATE_NOOP("MainWindow", "Elemental Ailments"), QT_TRANSLATE_NOOP("MainWindow", "Ignite"),
        QT_TRANSLATE_NOOP("MainWindow", "Frostbite"), QT_TRANSLATE_NOOP("MainWindow", "Freeze"),
        QT_TRANSLATE_NOOP("MainWindow", "Numbed"), QT_TRANSLATE_NOOP("MainWindow", "Trauma"),
        QT_TRANSLATE_NOOP("MainWindow", "Wilt"), QT_TRANSLATE_NOOP("MainWindow", "Ignite Damage"),
        QT_TRANSLATE_NOOP("MainWindow", "Trauma Damage"), QT_TRANSLATE_NOOP("MainWindow", "Wilt Damage"),
        QT_TRANSLATE_NOOP("MainWindow", "Crowd Control"), QT_TRANSLATE_NOOP("MainWindow", "Weaken"),
        QT_TRANSLATE_NOOP("MainWindow", "Blinding"), QT_TRANSLATE_NOOP("MainWindow", "Blinding and Weaken"),
        QT_TRANSLATE_NOOP("MainWindow", "Paralysis"), QT_TRANSLATE_NOOP("MainWindow", "Slow"),
        QT_TRANSLATE_NOOP("MainWindow", "Paralysis and Slow"), QT_TRANSLATE_NOOP("MainWindow", "Taunt"),
        QT_TRANSLATE_NOOP("MainWindow", "Curses"), QT_TRANSLATE_NOOP("MainWindow", "Hero Trait Effects"),
    };
    for (const char* word : kWords)
        if (english == word) return MainWindow::tr(word);
    return lang::name(QString::fromStdString(english));
}

// Below the Minions (addMinions), the hits on you whose transferred share kills one, when a hit you survive could.
static void addTransferred(StatRows* rows, const std::vector<tob::MinionDefences>& minions, const tob::Defences& d, bool crit) {
    if (d.toMinion <= 0.0 || minions.empty()) return;
    const QLocale numbers(QLocale::English);
    auto whole = [&](double v) { return std::isfinite(v) ? numbers.toString(std::llround(v)) : QString("-"); };
    const tob::Defences::TypeEhp* yours[] = {&d.physicalEhp, &d.fireEhp, &d.coldEhp, &d.lightningEhp, &d.erosionEhp};
    const QStringList types = damageTypes();
    std::vector<QStringList> grid;
    bool dies = false;
    for (int t = 0; t < types.size(); ++t) {
        const tob::MinionDefences& first = *std::min_element(minions.begin(), minions.end(),
                                                             [t](const auto& a, const auto& b) { return a.yourHit[t] < b.yourHit[t]; });
        const double kills = first.yourHit[t] / (crit ? d.enemyCritMultiplier : 1.0), max = crit ? yours[t]->maxCritHit : yours[t]->maxHit;
        dies = dies || kills < max;
        grid.push_back({types[t], whole(kills), whole(max)});
    }
    const QString share = QString::number(d.toMinion * 100.0, 'g', 3);
    const QString muted = theme::css(theme::current().muted);
    if (!dies) {
        rows->addNote(MainWindow::tr("<span style='color:%1'>They take %2 % of each hit on you, and live through that part of any hit you survive</span>").arg(muted, share));
        return;
    }
    rows->addNote(MainWindow::tr("<span style='color:%1'>They take %2 % of each hit on you: the hit from which that part kills one, beside the biggest you survive</span>").arg(muted, share));
    rows->addGrid({"", MainWindow::tr("Kills a Minion"), crit ? MainWindow::tr("Max hit (crit)") : MainWindow::tr("Max hit")}, grid);
}

// What your Synthetic Troops and Spirit Magi live through (tob/MinionDefence.h), three summon skills side by side.
static void addMinions(StatRows* rows, const std::vector<tob::MinionDefences>& minions, bool crit) {
    if (minions.empty()) return;
    const QLocale numbers(QLocale::English);
    auto whole = [&](double v) { return std::isfinite(v) ? numbers.toString(std::llround(v)) : MainWindow::tr("Immune"); };
    rows->addNote((crit ? MainWindow::tr("<span style='color:%1'>Your Minions: the biggest hit, before its Critical Strike, each survives</span>")
                        : MainWindow::tr("<span style='color:%1'>Your Minions: the biggest hit each survives</span>"))
                      .arg(theme::css(theme::current().muted)));
    constexpr std::size_t kSideBySide = 3;
    for (std::size_t from = 0; from < minions.size(); from += kSideBySide) {
        const std::size_t to = std::min(minions.size(), from + kSideBySide);
        QStringList header{""};
        std::vector<QStringList> grid;
        auto row = [&](const QString& name, auto value) {
            QStringList cells{name};
            for (std::size_t i = from; i < to; ++i) cells << value(minions[i]);
            grid.push_back(cells);
        };
        auto any = [&](double tob::MinionDefences::*what) {
            return std::any_of(minions.begin() + from, minions.begin() + to, [&](const tob::MinionDefences& m) { return m.*what >= 0.5; });
        };
        for (std::size_t i = from; i < to; ++i)
            header << lang::skill(QString::fromStdString(minions[i].skill)).remove(QRegularExpression("^(Summon |Module: )"));
        row(MainWindow::tr("Life"), [&](const auto& m) { return whole(m.maxLife); });
        if (any(&tob::MinionDefences::maxEnergyShield)) row(MainWindow::tr("Energy Shield"), [&](const auto& m) { return whole(m.maxEnergyShield); });
        if (any(&tob::MinionDefences::lifePerSecond)) row(MainWindow::tr("Life a second"), [&](const auto& m) { return whole(m.lifePerSecond); });
        if (any(&tob::MinionDefences::regainPerSecond)) row(MainWindow::tr("Regain a second, at half"), [&](const auto& m) { return whole(m.regainPerSecond); });
        if (any(&tob::MinionDefences::block)) row(MainWindow::tr("Block Chance"), [&](const auto& m) { return QString("%1%").arg(std::llround(m.block)); });
        if (any(&tob::MinionDefences::lifeLostPerSecond)) row(MainWindow::tr("Life lost a second"), [&](const auto& m) { return whole(m.lifeLostPerSecond); });
        const QStringList types = damageTypes();
        for (int t = 0; t < types.size(); ++t)
            row(types[t], [&](const auto& m) { return whole(crit ? m.types[t].maxCritHit : m.types[t].maxHit); });
        rows->addGrid(header, grid);
    }
}

// Hits taken with Injury Buffer (tob/HitSurvival.h): the biggest one of each type you live through at the moment it lands,
// and once its delayed part is spent; with the Config's enemy hit interval, also the biggest one taken again and again.
static void addHitSurvival(StatRows* rows, const tob::Defences& d) {
    const bool buffer = d.injuryBuffer > 0.0, repeated = d.enemyHitEvery > 0.0;
    const bool vault = d.held > 0.0;
    if (!buffer && !vault && !repeated) return;
    const tob::HitSurvival s = tob::hitSurvival(d);
    const QLocale numbers(QLocale::English);
    QStringList header{""};
    QString note;
    if (buffer || vault) header << MainWindow::tr("On impact") << MainWindow::tr("After 4 s");
    if (vault)
        note += MainWindow::tr("Stasis Vault: %1 % of each hit is held for %2 s, then taken at %3 %. ")
                    .arg(QString::number(d.held * 100.0, 'g', 3), QString::number(d.heldSeconds, 'g', 3), QString::number(d.heldTaken * 100.0, 'g', 3));
    if (buffer) {
        note += MainWindow::tr("Injury Buffer %1 %: this part of each hit is taken over the next 4 s. ").arg(QString::number(d.injuryBuffer, 'g', 3));
    }
    if (repeated) {
        header << MainWindow::tr("Every %1 s").arg(QString::number(d.enemyHitEvery, 'g', 3));
        note += MainWindow::tr("Repeated hits last %1 s. ").arg(QString::number(d.enemyFightSeconds, 'g', 4));
    }
    note += MainWindow::tr("Biggest hit survived, with Life Regeneration, Energy Shield Charge, and Regain while you keep hitting");
    std::vector<QStringList> grid;
    for (const auto& [name, e] : {std::pair{MainWindow::tr("Physical"), d.physicalEhp}, {MainWindow::tr("Fire"), d.fireEhp}, {MainWindow::tr("Cold"), d.coldEhp},
                                  {MainWindow::tr("Lightning"), d.lightningEhp}, {MainWindow::tr("Erosion"), d.erosionEhp}}) {
        auto hit = [&](double pool) { return e.taken > 0.0 ? numbers.toString(std::llround(pool / e.taken / d.simulatedCrit())) : QString("-"); };
        QStringList row{name};
        if (buffer || vault) row << hit(s.impact) << hit(s.full);
        if (repeated) row << hit(s.repeated);
        grid.push_back(row);
    }
    rows->addNote(QString("<span style='color:%1'>%2</span>").arg(theme::css(theme::current().muted), note));
    rows->addGrid(header, grid);
}

namespace {

// A picker inside a list that scrolls: the wheel scrolls the list, and does not change the pick on its way past.
class ListPicker : public QComboBox {
protected:
    void wheelEvent(QWheelEvent* event) override { event->ignore(); }
};

}  // namespace

// Main's list under the DPS headline: each Full DPS skill's part, the picker, and the picked skill's rows. One list that
// scrolls, so a build with many skills takes nothing from the defences below.
QWidget* MainWindow::makeDpsList() {
    auto* list = new QWidget;
    auto* v = new QVBoxLayout(list);
    v->setContentsMargins(0, 0, 0, 0);
    dpsParts_ = new StatRows;
    dpsParts_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);   // as tall as its rows
    dpsParts_->hide();
    v->addWidget(dpsParts_);
    dpsSkill_ = new ListPicker;
    dpsSkill_->setObjectName("dpsSkill");
    dpsSkill_->setToolTip(tr("The skill whose numbers show below and on the Sheet and Calcs: the main skill or a skill ticked "
                          "\"Full DPS\" on the Skills tab"));
    dpsSkill_->hide();
    v->addWidget(dpsSkill_);
    dpsRows_ = new StatRows;
    v->addWidget(dpsRows_, 1);
    QScrollArea* scroll = StatRows::scrolling(list);
    scroll->setObjectName("dpsList");
    return scroll;
}

// The defences under the orbs, in the same rows; the Max hit (crit) button draws them again without a new calculation.
void MainWindow::showDefenceRows() {
    defenceStats_->begin();
    if (!shownDefences_) return;
    const Defences& d = *shownDefences_;
    const bool critHit = maxHitCrit_->isChecked();
    const QString muted = theme::css(theme::current().muted);
    auto defRow = [this](const QString& name, const QString& value) { defenceStats_->addRow(name, value); };
    auto pct = [](double v, int digits = 1) { return QString::number(v, 'f', digits) + " %"; };
    defRow(tr("Armor"), tr("%1 <span style='color:%2'>(%3 Physical, %4 other)</span>")
                        .arg(QString::number(std::llround(d.armor)), muted, pct(d.armorReduction * 100.0),
                             pct(d.armorReductionNonPhysical * 100.0)));
    defRow(tr("Evasion"), tr("%1 <span style='color:%2'>(%3 attacks, %4 spells)</span>")
                          .arg(QString::number(std::llround(d.evasion)), muted, pct(d.evadeChance * 100.0),
                               pct(d.spellEvadeChance * 100.0)));
    if (d.avoidChance > 0 && d.avoidChance == d.spellAvoidChance)
        defRow(tr("Chance to avoid damage"), pct(d.avoidChance * 100.0, 0));
    else if (d.spellAvoidChance > 0)
        defRow(tr("Chance to avoid damage"), tr("%1 Attack, %2 Spell").arg(pct(d.avoidChance * 100.0, 0), pct(d.spellAvoidChance * 100.0, 0)));
    if (d.enemyHitEvery > 0 && d.deflectionHeld > 0)
        defRow(tr("Deflection"), tr("%1 of %2 stacks <span style='color:%3'>when a hit lands</span>").arg(QString::number(d.deflectionHeld, 'g', 2), QString::number(d.deflectionMax), muted));
    else if (d.deflectionLess > 0) defRow(tr("Deflection"), tr("%1 <span style='color:%2'>less damage on the hit after an evade</span>").arg(pct(d.deflectionLess * 100.0, 0), muted));
    if (d.ailmentAvoidance > 0) defRow(tr("Chance to avoid Elemental Ailments"), pct(d.ailmentAvoidance, 0));
    if (!d.immunities.empty()) {
        QStringList names;
        for (const std::string& name : d.immunities) names << engineWord(name);
        defRow(tr("Immune to"), names.join(", "));
    }
    QStringList effects;
    for (const auto& e : d.effectsReceived)
        if (e.own && e.share > 0.0) effects << QString("%1 %2").arg(engineWord(e.effect), pct(e.share * 100.0, 0));
    if (!effects.empty()) defRow(tr("Effect on you"), effects.join(", "));
    // Resistances as in game: what applies (past the max, the lines' total in brackets, as crit chance), then the max;
    // amber (check this again, owner 2026-12-04) when the lines fall short of the max.
    auto resistance = [&](const QString& name, const Defences::Resistance& res) {
        QString shown = QString::fromStdString(resistanceText(res));
        if (res.effective < res.max) shown = checkcolour::span(shown);
        defRow(name, tr("%1 <span style='color:%2'>/ %3 max</span>").arg(shown, muted, pct(res.max, 0)));
    };
    resistance(tr("Fire Resistance"), d.fire);
    resistance(tr("Cold Resistance"), d.cold);
    resistance(tr("Lightning Resistance"), d.lightning);
    resistance(tr("Erosion Resistance"), d.erosion);
    defRow(tr("Block chance"), tr("%1 Attack%3, %2 Spell%4").arg(pct(d.attackBlock, 0), pct(d.spellBlock, 0),
                                                                       d.attackBlockLucky && !d.spellBlockLucky ? tr(" (Lucky)") : "",
                                                                       !d.spellBlockLucky ? "" : d.attackBlockLucky ? tr(", Lucky") : tr(" (Lucky)")));
    defRow(tr("Block ratio"), d.blockRatio == d.spellBlockRatio ? pct(d.blockRatio, 0)
                                                            : tr("%1 Attack, %2 Spell").arg(pct(d.blockRatio, 0), pct(d.spellBlockRatio, 0)));
    if (d.blockedAvoidChance > 0) defRow(tr("Chance to avoid Blocked damage"), pct(d.blockedAvoidChance * 100.0, 0));
    if (d.bulwark > 0) defRow(tr("Bulwark"), tr("%1 <span style='color:%2'>every %3 s</span>").arg(QString::number(std::llround(d.bulwark)), muted, QString::number(d.bulwarkEvery, 'g', 3)));
    if (d.stoneskin > 0.0)
        defRow(tr("Stoneskin"), tr("%1 <span style='color:%2'>(absorbs %3 of each hit)</span>").arg(QString::number(std::llround(d.stoneskin)), muted, pct(d.stoneskinAbsorption * 100.0, 0)));
    if (d.elementalShield > 0.0)
        defRow(tr("Elemental Shield"), tr("%1 <span style='color:%2'>(absorbs %3 of Elemental Damage)</span>").arg(QString::number(std::llround(d.elementalShield)), muted, pct(d.elementalShieldAbsorption * 100.0, 0)));
    if (d.barrierShield > 0.0)
        defRow(tr("Barrier"), tr("%1 <span style='color:%2'>(absorbs %3 of each hit)</span>").arg(QString::number(std::llround(d.barrierShield)), muted, pct(d.barrierAbsorption * 100.0, 0)));
    if (d.temporaryMana >= 0.5) defRow(tr("Temporary Mana"), QString::number(std::llround(d.temporaryMana)));
    if (d.temporaryLife >= 0.5) defRow(tr("Temporary Life"), QString::number(std::llround(d.temporaryLife)));
    if (d.toMinion > 0.0) defRow(tr("Taken by your Minions"), tr("%1 <span style='color:%2'>of each hit you take</span>").arg(pct(d.toMinion * 100.0, 0), muted));
    for (const Defences::FatalSave& s : d.fatalSaves) {
        QString shown = s.restores <= 0.0 ? tr("%1 chance to keep 1 Life").arg(pct(s.chance, 0))
                                          : tr("restores %1 of Max Life%2").arg(pct(s.restores, 0), s.everything ? tr(", Energy Shield and Mana") : "");
        if (s.temporary > 0.0)
            shown = tr("Temporary Life of %1 of Max Life, lost over %2 s").arg(pct(s.temporary, 0), QString::number(s.lostOver, 'g', 3));
        if (s.takenLess > 0.0) shown += tr(", then -%1 damage taken for %2 s").arg(pct(s.takenLess, 0), QString::number(s.seconds, 'g', 3));
        if (s.interval > 0.0) shown += tr(" <span style='color:%1'>every %2 s</span>").arg(muted, QString::number(s.interval, 'g', 3));
        defRow(tr("On Fatal Damage"), shown);
    }
    // Regain, and what Twinblade Onslaught turns into Restoration Over Time in place of dual wielding's Attack Block.
    auto regain = [&](const QString& name, double onHit, double interval, double asRestoration) {   // % of missing
        if (onHit <= 0.0 && asRestoration <= 0.0) return;
        QString shown = tr("%1 <span style='color:%2'>every %3 s</span>").arg(pct(onHit), muted, QString::number(interval, 'f', 2));
        if (asRestoration > 0.0)
            shown += tr(" <span style='color:%1'>+ %2 of missing over %3 s (Restoration Over Time)</span>")
                         .arg(muted, pct(asRestoration), QString::number(d.regainRestorationSeconds, 'g', 3));
        defRow(name, shown);
    };
    regain(tr("Life Regain"), d.lifeRegain, d.lifeRegainInterval, d.lifeRegainAsRestoration);
    regain(tr("Shield Regain"), d.shieldRegain, d.shieldRegainInterval, d.shieldRegainAsRestoration);
    // Its speed with no Energy Shield left, when a line makes it depend on how much is.
    if (d.maxEnergyShield > 0.0)
        defRow(tr("Energy Shield Charge"),
               tr("%1 <span style='color:%2'>a second, %3 s after the last hit%4</span>")
                   .arg(QString::number(std::llround(d.maxEnergyShield * 0.2 * d.shieldCharge.speedAt(0.0))), muted,
                        QString::number(2.0 * d.energyShieldChargeIntervalMultiplier, 'g', 3),
                        d.shieldCharge.perOwned.empty() ? "" : tr(", when empty")));
    if (d.lifeRegenPerSecond > 0.0)
        defRow(tr("Life Regeneration"), tr("%1 <span style='color:%2'>a second (%3 of Max Life)</span>")
                                        .arg(QString::number(d.lifeRegenPerSecond, 'f', 1), muted,
                                             pct(d.maxLife > 0.0 ? d.lifeRegenPerSecond / d.maxLife * 100.0 : 0.0)));
    for (const Defences::RestorationSkill& s : d.restorationSkills) {
        QString more = s.seconds > 0.0 ? tr(" over %1 s").arg(QString::number(s.seconds, 'g', 3)) : tr(" at once");
        using On = RestorationTrigger::On;
        if (s.on == On::Life && s.below < 100.0) more += tr(", under %1 Life").arg(pct(s.below, 0));
        if (s.on == On::Shield) more += tr(", under %1 Energy Shield").arg(pct(s.below, 0));
        if (s.on == On::Severe) more += tr(", on a Severe Injury");
        if (s.on == On::Ready) more += tr(", whatever your Life");
        const bool ready = s.on == On::Ready;   // its charges are used up before the fight
        if (s.every > 0.0) more += tr(", every %1 s").arg(QString::number(ready ? std::max(s.every, s.cooldown) : s.every, 'f', 1));
        else if (s.severeCharge <= 0.0) more += ready ? tr(", no charge left for a fight") : tr(", once a fight");
        if (s.severeCharge > 0.0) more += tr(", charged by Severe Injuries");
        if (s.charges > 1.0) more += tr(", %1 charges").arg(s.charges);
        const double low = s.on == On::Life && s.below <= 35.0 ? s.atLowLife : 1.0;
        defRow(lang::skill(QString::fromStdString(s.name)), tr("%1 Life <span style='color:%2'>%3</span>").arg(QString::number(std::llround(s.life * low)), muted, more));
    }
    // What comes back each second, with half of the pool missing (Regain and some restores give a share of that).
    auto recovery = [&](const QString& name, double perSecond, const QString& more) {
        if (perSecond >= 0.5)
            defRow(name, tr("%1 <span style='color:%2'>a second%3</span>").arg(QString::number(std::llround(perSecond)), muted, more));
    };
    recovery(tr("Life recovery"), d.lifeRecovery(0.5), tr(", with half your Life missing"));
    recovery(tr("Energy Shield recovery"), d.shieldRecovery(0.5), tr(", with half of it missing, before Charge"));
    recovery(tr("Mana recovery"), d.manaRecovery, d.manaSpent > 0.0 ? tr(", you spend %1").arg(std::llround(d.manaSpent)) : QString());
    recovery(tr("Life you spend"), d.lifeLoss(0.5), tr(", with half your Life left"));
    recovery(tr("Energy Shield you spend"), d.shieldLoss(0.5), tr(", with half of it left"));
    // Effective HP by incoming damage type (Defence.h): the biggest hit survived, the average over many attack or
    // spell hits, and damage over time.
    const QLocale numbers(QLocale::English);
    auto whole = [&numbers](double v) { return std::isfinite(v) ? numbers.toString(std::llround(v)) : QString("-"); };
    defenceStats_->addNote(tr("<span style='color:%1'>Effective HP: pool %2 (unsealed Life, Energy Shield and Mana taken "
                                   "first)</span>").arg(muted, whole(d.ehpPool)));
    if (d.enemyCritChance > 0.0)
        defenceStats_->addNote(tr("<span style='color:%1'>Enemy hits: %2 Critical Strikes, each x%3 damage after your "
                                       "mitigation</span>")
                                   .arg(muted, pct(d.enemyCritChance * 100.0), QString::number(d.enemyCritMultiplier, 'g', 4)));
    if (critHit)
        defenceStats_->addNote(tr("<span style='color:%1'>Max hit (crit): the biggest hit, before its Critical Strike's x%2, "
                                       "you survive</span>").arg(muted, QString::number(d.enemyCritMultiplier, 'g', 4)));
    std::vector<QStringList> ehp;
    for (const auto& [name, e] : {std::pair{tr("Physical"), d.physicalEhp}, {tr("Fire"), d.fireEhp}, {tr("Cold"), d.coldEhp},
                                  {tr("Lightning"), d.lightningEhp}, {tr("Erosion"), d.erosionEhp}})
        ehp.push_back({name, whole(critHit ? e.maxCritHit : e.maxHit), whole(e.attackEhp), whole(e.spellEhp), whole(e.dotEhp)});
    defenceStats_->addGrid({"", critHit ? tr("Max hit (crit)") : tr("Max hit"), tr("Attacks"), tr("Spells"), tr("DoT")}, ehp);
    for (const auto& [ailment, ehp] : d.ailmentEhp)
        defRow(tr("%1 Damage survived").arg(engineWord(ailment)), std::isfinite(ehp) ? whole(ehp) : tr("Immune"));
    addHitSurvival(defenceStats_, d);
    const std::vector<tob::MinionDefences> minions = tob::minionDefences(*state_, d);
    addMinions(defenceStats_, minions, critHit);
    addTransferred(defenceStats_, minions, d, critHit);
    defenceStats_->end();
}

void MainWindow::calculateBuild() {
    SkillDpsResult r;
    headlineDps_ = 0.0;
    QElapsedTimer clock;
    clock.start();
    try {
        *state_ = loadBuild(data_, build_);
        if (skillsEditor_) skillsEditor_->setSkillLevels(state_->skillLevels, state_->slotNames);
        r = calculateMainSkillDps(*state_);
        statusBar()->showMessage(tr("Recalculated in %1 ms").arg(clock.elapsed()));
    } catch (const std::exception& e) {
        output_->setHtml("<h2>" + tr("Calculation failed") + "</h2><p>" + html(e.what()) + "</p>");
        dpsRows_->clear();
        dpsParts_->hide();
        dpsSkill_->hide();
        clearDetails();
        return;
    }
    if (state_->main.name.empty()) {
        output_->setHtml(tr("<h2>No main skill</h2><p>Pick a main skill on the <i>Skills</i> tab.</p>"));
        dpsRows_->clear();
        dpsParts_->hide();
        dpsSkill_->hide();
        defences_->setDefences(calculateDefences(*state_));
        shownDefences_.reset();
        defenceStats_->clear();
        clearDetails();
        showOpenResults();
        return;
    }

    int unsupported = 0;
    for (const LineReport& l : state_->lines) unsupported += l.ok ? 0 : 1;

    // Styled like the Sheet tab: a muted caption, the headline number, and rows in the App style's boxes (StatRows).
    output_->begin();
    const QPalette pal = QApplication::palette();
    auto mixed = [&pal](double t) {
        const QColor a = pal.color(QPalette::Base), b = pal.color(QPalette::Text);
        return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                                a.blueF() + (b.blueF() - a.blueF()) * t).name();
    };
    const QString muted = mixed(0.55);
    // Full DPS: the main skill and the skills ticked "Full DPS" on the Skills tab.
    FullDpsResult full;
    try {
        full = calculateFullDps(data_, build_, &r);
    } catch (const std::exception&) {
        full = {};
    }
    // The skills listed and pickable: each Full DPS part, and after one that triggers Burst (Anger), Burst as a skill of
    // its own (owner, 2026-11-09), its DPS taken out of that part's.
    struct Entry {
        QString label;
        double dps;
        SkillDpsResult result;
    };
    std::vector<Entry> entries;
    // `share`: a skill in a hand-cast rotation counts for its share of the time (FullDpsPart::rotationShare), its Burst and
    // Seething Spirit too.
    auto addEntry = [&entries](const QString& label, double dps, const SkillDpsResult& result, double share = 1.0) {
        entries.push_back({label, dps, result});
        // Burst (Anger) and the Seething Spirit (Seething Silhouette): skills of their own (owner, 2026-11-09).
        const std::size_t at = entries.size() - 1;
        for (const auto& [name, extra] : {std::pair{tr("Burst"), result.burst}, std::pair{tr("Seething Spirit"), result.seethingSpirit}})
            if (extra) {
                entries[at].dps -= extra->dps * share;
                const QString casts = extra == result.seethingSpirit && !result.seethingSpiritSkill.empty()
                                          ? QString(": %1").arg(lang::skill(QString::fromStdString(result.seethingSpiritSkill)))
                                          : QString();
                entries.push_back({tr("%1%2 (Berserk %3% of the time)").arg(name, casts).arg(result.berserkUptime * 100.0, 0, 'f', 0),
                                   extra->dps * share, *extra});
            }
    };
    if (full.parts.empty()) addEntry(lang::skill(QString::fromStdString(state_->main.name)), r.dps, r);
    for (const FullDpsPart& part : full.parts) {
        QString label = lang::skill(QString::fromStdString(part.skill)) + (part.main ? tr(" (main skill)") : "");
        if (part.result.wrongWeapon && part.dps <= 0.0)
            label += tr(" (your weapon cannot use it)");
        else if (part.rotationCasts > 0.0)
            label += tr(" (%1 a rotation, %2% of the time)").arg(part.rotationCasts).arg(part.rotationShare * 100.0, 0, 'f', 0);
        else if (part.rotationShare <= 0.0)
            label += tr(" (cast all the time: counted with the main skill)");
        else if (part.rotationShare < 1.0)
            label += tr(" (Mobility skill, once every 4 s)");
        addEntry(label, part.dps, part.result, part.rotationShare);
    }
    const bool withOthers = entries.size() > 1;
    headlineDps_ = withOthers && !full.parts.empty() ? full.dps : r.dps;
    if (withOthers) {
        output_->addNote(tr("<span style='color:%1; font-size:large'>Full DPS (%2 skills)</span>").arg(muted).arg(entries.size()));
        output_->addNote(QString("<span style='font-size:xx-large; font-weight:bold'>%1</span> <span style='color:%2; "
                                 "font-size:large; font-weight:bold'>DPS</span>").arg(shortNumber(full.parts.empty() ? r.dps : full.dps), muted));
    } else {
        output_->addNote(QString("<span style='color:%1; font-size:large'>%2</span>").arg(muted, lang::skill(QString::fromStdString(state_->main.name)).toHtmlEscaped()));
        output_->addNote(QString("<span style='font-size:xx-large; font-weight:bold'>%1</span> <span style='color:%2; "
                                 "font-size:large; font-weight:bold'>DPS</span>").arg(shortNumber(r.dps), muted));
    }
    if (!withOthers && r.wrongWeapon && r.dps <= 0.0)
        output_->addNote(QString("<span style='color:%1'>%2</span>").arg(theme::css(theme::current().error), tr("Your weapon cannot use this skill, and nothing triggers it.")));
    if (unsupported > 0)
        output_->addNote(QString("<span style='color:%1'>%2</span> <a href='unsupported' style='color:%3'>%4</a>")
                             .arg(theme::css(theme::current().error),
                                  unsupported == 1 ? tr("1 affix is not supported yet and left out of the DPS.")
                                                   : tr("%1 affixes are not supported yet and left out of the DPS.").arg(unsupported),
                                  theme::css(theme::current().link), unsupported == 1 ? tr("Show it") : tr("Show them")));
    output_->end();
    dpsParts_->begin();
    if (withOthers)
        for (const Entry& e : entries) dpsParts_->addRow(e.label.toHtmlEscaped(), shortNumber(e.dps));
    dpsParts_->end();
    dpsParts_->setVisible(withOthers);
    defences_->setDefences(r.defences);

    shownDefences_ = std::make_unique<tob::Defences>(r.defences);
    showDefenceRows();

    // The skills the Sheet and Calcs can show; the picked one stays picked when it is still there.
    const QString picked = sheetSkill_->currentText();
    detailResults_.clear();
    for (const Entry& e : entries) detailResults_.emplace_back(e.label, e.result);
    {   // the Dummy tab: the main skill, or each Full DPS part
        std::vector<SkillDpsResult> skills;
        if (full.parts.empty()) skills.push_back(r);
        for (const FullDpsPart& part : full.parts) skills.push_back(part.result);
        dummy_->setBuild(&data_, build_);
        netherrealm_->setBuild(build_);
        if (advancedDummy_) {
            advancedDummy_->setBuild(&data_, build_);
            advancedDummy_->setResults(skills);
        }
        dummy_->setResults(std::move(skills));
    }
    {
        const QSignalBlocker a(sheetSkill_), b(calcsSkill_), c(dpsSkill_);
        for (QComboBox* picker : {sheetSkill_, calcsSkill_, dpsSkill_}) {
            picker->clear();
            for (const auto& entry : detailResults_) picker->addItem(entry.first);
        }
        // The picked skill stays picked; at first the highest-DPS one (owner, 2026-11-01: the main skill may not be
        // the build's damage).
        int at = sheetSkill_->findText(picked);
        if (at < 0) {
            at = 0;
            for (std::size_t i = 1; i < detailResults_.size(); ++i)
                if (detailResults_[i].second.dps > detailResults_[at].second.dps) at = static_cast<int>(i);
        }
        for (QComboBox* picker : {sheetSkill_, calcsSkill_, dpsSkill_}) picker->setCurrentIndex(at);
    }
    showSkillPickers();
    showAreas(full, r);
    showSkillDetails();
}

// The lists to pick a skill from, where there is more than one; the Sheet's Area tab shows every skill at once.
void MainWindow::showSkillPickers() {
    const bool several = detailResults_.size() > 1;
    const auto* parts = findChild<QTabBar*>("sheetParts");
    sheetSkill_->setVisible(several && !(parts && parts->currentIndex() == 2));
    calcsSkill_->setVisible(several);
    dpsSkill_->setVisible(several);
}

// The Sheet's Area tab: the Full DPS skills, or the main skill alone.
void MainWindow::showAreas(const FullDpsResult& full, const SkillDpsResult& main) {
    std::vector<std::pair<std::string, const SkillDpsResult*>> skills;
    if (full.parts.empty()) skills.emplace_back(state_->main.name, &main);
    for (const FullDpsPart& part : full.parts) skills.emplace_back(part.skill, &part.result);
    areaPage_->setMap(tob::areaMap(skills), true);
}

// The DPS panel's rows for the skill picked above them (the main skill alone, or a Full DPS skill).
void MainWindow::showDpsRows(const SkillDpsResult& shown) {
    const QPalette pal = QApplication::palette();
    auto mixed = [&pal](double t) {
        const QColor a = pal.color(QPalette::Base), b = pal.color(QPalette::Text);
        return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                                a.blueF() + (b.blueF() - a.blueF()) * t).name();
    };
    const QString muted = mixed(0.55);
    dpsRows_->begin();
    auto row = [this](const QString& name, const QString& value) { dpsRows_->addRow(name, value); };
    if (shown.uncappedDps > shown.dps)
        row(tr("Uncapped DPS (damage cap is on)"), shortNumber(shown.uncappedDps) +
                                                   (shown.cappedWindows > 0 ? tr(", %1% of windows capped").arg(shown.cappedWindows * 100.0, 0, 'f', 0)
                                                                        : QString()));
    row(tr("Hit DPS"), shortNumber(shown.hitDps));
    for (const AilmentDps& a : shown.ailments)
        row(tr("%1 DPS").arg(engineWord(wording::name(QString::fromStdString(a.name)).toStdString())), shortNumber(a.dps) + tr(" (%1 stacks)").arg(a.stacks, 0, 'f', 2));
    if (shown.reapingDps > 0) row(tr("Reaping DPS"), shortNumber(shown.reapingDps));
    if (shown.explosionDps > 0) row(tr("Explosion DPS"), shortNumber(shown.explosionDps));
    if (shown.rippleDps > 0) row(tr("Spell Ripple DPS"), shortNumber(shown.rippleDps));
    if (shown.baptismDps > 0) row(tr("Mercury Baptism DPS"), shortNumber(shown.baptismDps));
    if (shown.markTriggerDps > 0) row(tr("Hyper Blast DPS"), shortNumber(shown.markTriggerDps));
    if (shown.deteriorationDps > 0) row(tr("Deterioration DPS"), shortNumber(shown.deteriorationDps));
    // Not on the dummy (infinite life): a prediction for an Elite, in the DPS above only with Config "ill omen".
    if (shown.depravityDps > 0)
        row(state_->config.flag("onset of depravity") ? tr("Onset of Depravity DPS") : tr("Predicted Onset of Depravity DPS (not on dummy)"),
            shortNumber(shown.depravityDps));
    if (shown.illOmenDps > 0)
        row(state_->config.flag("ill omen") ? tr("Ill Omen DPS") : tr("Predicted Ill Omen DPS (not on dummy)"), shortNumber(shown.illOmenDps));
    row(tr("Average hit"), shortNumber(shown.averageHit));
    row(tr("Casts / attacks per second"), QString::number(shown.castsPerSecond, 'f', 3));
    row(tr("Hits per cast"), QString::number(shown.hitsPerCast, 'f', 2));
    if (shown.tangles > 1) row(tr("Tangles"), QString::number(shown.tangles, 'f', 0));
    if (shown.blurRating > 0)
        row(tr("Average Blur Rating"), QString::number(shown.blurRating, 'f', 1) +
                                       QString(shown.blurRefreshed ? tr(" (refreshed every %1 s)") : tr(" (Blur ends every %1 s)"))
                                           .arg(shown.blurCycle, 0, 'g', 3));
    row(tr("Crit chance"), QString::number(shown.critChance * 100.0, 'f', 2) + " %");
    row(tr("Crit multiplier"), QString::number(shown.critMultiplier * 100.0, 'f', 1) + " %");
    if (shown.spellBurstsPerSecond > 0)
        row(tr("Spell Bursts per second"), tr("%1 x %2 casts").arg(shown.spellBurstsPerSecond, 0, 'f', 3).arg(shown.spellBurstCasts));
    if (shown.multistrikeAttacks > 1) row(tr("Attacks per Multistrike"), QString::number(shown.multistrikeAttacks, 'f', 2));
    // Energy: character level and gear Energy, spent on unlocking support skill slots.
    const double energy = state_->config.var("energy").value_or(0.0);
    const double spent = state_->config.var("energy spent").value_or(0.0);
    const double over = energy - spent;   // "remaining energy" stops at 0 (Config.cpp)
    const double remaining = over < 0.0 ? over : state_->config.var("remaining energy").value_or(over);
    QString energyText = tr("%1 left (%2 of %3 on support slots)").arg(remaining).arg(spent).arg(energy);
    if (remaining < 0) energyText = checkcolour::span(energyText);   // amber: a check, not an error (owner, 2026-12-04)
    row(tr("Energy"), energyText);
    skillsEditor_->setEnergy(energy, spent);
    if (remaining < 0)
        dpsRows_->addNote(tr("<span style='color:%1'>The support skill slots in use need more Energy than the character has. "
                                  "Set the character level (Talents tab) and each item's Energy (Gear tab).</span>").arg(checkcolour::name()));

    // The hero trait's own figures (a tester's request; owner, 2026-12-23), as the Sheet's Hero Trait Effects lists them.
    // The Three Saints' levels come before them the same way (a tester's request, 2026-12-23).
    for (const auto* stats : {&shown.gearStats, &shown.traitStats}) {
        if (stats->empty()) continue;
        dpsRows_->addNote(QString("<span style='color:%1; font-weight:bold'>%2</span>").arg(muted, engineWord(stats->front().group).toHtmlEscaped()));
        for (const SheetStat& s : *stats) row(traitwords::name(s.name).toHtmlEscaped(), traitwords::value(s.value).toHtmlEscaped());
    }
    if (shown.components.size() > 1) {
        dpsRows_->addNote(tr("<span style='color:%1; font-weight:bold'>Parts</span>").arg(muted));
        for (const ComponentDps& c : shown.components)
            row(lang::skill(wording::name(QString::fromStdString(c.name))).toHtmlEscaped() + (c.included ? "" : tr(" (excluded)")), shortNumber(c.dps));
    }
    dpsRows_->addNote(tr("<span style='color:%1'>Stats and their sources are on the <i>Sheet</i> tab; the full calculation "
                              "is on <i>Calcs</i>.</span>").arg(muted));
    dpsRows_->end();
}

void MainWindow::showSkillDetails() {
    const int at = sheetSkill_->currentIndex();
    if (at < 0 || at >= static_cast<int>(detailResults_.size())) return;
    showDpsRows(detailResults_[at].second);
    sheetStale_ = calcsStale_ = true;
    showOpenResults();
}

// No main skill, or none that could be worked out: nothing on the Sheet, Calcs and Dummy.
void MainWindow::clearDetails() {
    sheet_->clear();
    areaPage_->setMap({}, false);
    calcs_->clear();
    sheetStale_ = calcsStale_ = false;
    dummy_->setResults({});
    netherrealm_->setBuild(build_);
}

// Fills the open results tab when a calculation (or another skill picked) came since it was last filled.
void MainWindow::showOpenResults() {
    const QWidget* open = resultTabs_->currentWidget();
    if (!open) return;   // the window is closing
    if (sheetStale_ && open->isAncestorOf(sheet_)) showSheet();
    if (calcsStale_ && open->isAncestorOf(calcs_)) showCalcs();
}

void MainWindow::showCalcs() {
    calcsStale_ = false;
    const SkillDpsResult& r = detailResults_[sheetSkill_->currentIndex()].second;
    // Sheet: group > stat > source kind > source. Calcs: section > line. Rows the user opened stay open.
    std::vector<TreeNode> calcSections;
    for (const auto& [section, lines] : r.breakdown.sections) {
        TreeNode& node = calcSections.emplace_back(TreeNode{QString::fromStdString(section), {}, {}});
        // "Skill level 36: x4.116" -> name and value.
        static const QRegularExpression kFactor(R"(^(.*): (x[\d.]+)$)");
        // The engine writes big numbers as "3.868e+12"; Calcs shows them as the DPS panel does ("3.868T").
        static const QRegularExpression kExponent(R"(\b\d+(?:\.\d+)?e\+?\d+\b)");
        for (const std::string& line : lines) {
            QString text = QString::fromStdString(line);
            for (QRegularExpressionMatch e; (e = kExponent.match(text)).hasMatch();)
                text.replace(e.capturedStart(), e.capturedLength(), shortNumber(e.captured().toDouble()));
            for (const ComponentDps& c : r.components)   // "combo starter 1: ...": the part by its name
                if (const QString part = QString::fromStdString(c.name); text.startsWith(part + ":")) text.replace(0, part.size(), wording::name(part));
            const QRegularExpressionMatch m = kFactor.match(text);
            node.kids.push_back(m.hasMatch() ? TreeNode{m.captured(1), m.captured(2), {}} : TreeNode{text, {}, {}});
        }
    }
    // The hit and the DPS it adds up to first, the rest (sources, buffs) after.
    std::stable_sort(calcSections.begin(), calcSections.end(), [](const TreeNode& a, const TreeNode& b) {
        auto rank = [](const QString& s) { return s == "Hit" ? 0 : s == "DPS" ? 1 : 2; };
        return rank(a.text) < rank(b.text);
    });
    fillTree(calcs_, calcSections, {"Hit", "DPS"});
    filterTree(calcs_);
}

void MainWindow::showSheet() {
    sheetStale_ = false;
    const SkillDpsResult& r = detailResults_[sheetSkill_->currentIndex()].second;
    std::vector<TreeNode> groups;
    // The first Overall DPS row is the skill's DPS: without Burst's, which is listed as a skill of its own (owner, 2026-11-09).
    bool total = true;
    for (const SheetStat& s : r.sheet) {
        const QString group = QString::fromStdString(s.group), name = QString::fromStdString(s.name);
        if (groups.empty() || groups.back().text != group) groups.push_back({group, {}, {}});
        QString value = QString::fromStdString(s.value);
        if (s.group == "Overall" && name.endsWith("DPS")) {
            value = shortNumber(total ? r.dps - (r.burst ? r.burst->dps : 0.0) - (r.seethingSpirit ? r.seethingSpirit->dps : 0.0) : value.toDouble());
            total = false;
        }
        groups.back().kids.push_back({name, value, nestSources(data_, s.sources)});
    }
    fillTree(sheet_, groups, {});
    filterTree(sheet_);
}

// The affixes the calculation left out, each with its source and the reason, opened from Main's note (owner, 2026-12-25:
// in place of the Affixes tab, which was empty for nearly every build).
void MainWindow::showUnsupported() {
    auto* dialog = new QDialog(this);
    dialog->setObjectName("unsupportedAffixes");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Unsupported affixes"));
    auto* layout = new QVBoxLayout(dialog);
    auto* table = new QTableWidget(0, 3);
    table->setHorizontalHeaderLabels({tr("Affix"), tr("Source"), tr("Reason")});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setWordWrap(true);
    for (const LineReport& l : state_->lines) {
        if (l.ok) continue;
        const int row = table->rowCount();
        table->insertRow(row);
        table->setItem(row, 0, new QTableWidgetItem(QString::fromStdString(l.line)));
        table->setItem(row, 1, new QTableWidgetItem(wording::source(data_, QString::fromStdString(l.source))));
        table->setItem(row, 2, new QTableWidgetItem(wording::capital(QString::fromStdString(l.error))));
    }
    layout->addWidget(table);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog->resize(820, 360);
    dialog->open();
    table->resizeRowsToContents();   // once the columns have their widths
}
