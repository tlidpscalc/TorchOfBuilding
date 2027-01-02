#include "HeroEditor.h"
#include "ItemSeason.h"
#include "Keywords.h"

#include "CheckColour.h"
#include "CraftUndo.h"
#include "DpsStrip.h"
#include "ModDps.h"
#include "HoverStyle.h"
#include "Editors.h"
#include "GameImages.h"
#include "GearView.h"
#include "HeroBoard.h"
#include "Lang.h"
#include "Searchable.h"
#include "SkillBoard.h"
#include "SkillCard.h"
#include "SkillPicker.h"
#include "Theme.h"
#include "tob/Loadouts.h"
#include "tob/Upgrades.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QEvent>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QShowEvent>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <numbers>
#include <regex>
#include <set>
#include <tuple>

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

const char* kMemoryNames[] = {"Memory of Origin", "Memory of Discipline", "Memory of Progress"};
const char* kMemorySlots[] = {"Origin", "Discipline", "Progress"};
const char* kPickLevels[] = {"45", "60", "75"};
const char* kRarities[] = {"Normal", "Magic", "Rare", "Epic", "Ultimate"};

// Per rarity (owner): Intelligence at level 1 and at the level cap, the cap, fixed affixes, random
// affixes (gained at memory levels 20 and 40), and the best affix tier that can roll.
constexpr double kStart[] = {10, 17, 23, 30, 37};
constexpr double kMax[] = {30, 50, 70, 90, 110};
constexpr int kCap[] = {10, 20, 30, 40, 50};
constexpr int kFixed[] = {0, 1, 1, 2, 2};
constexpr int kRandomMax[] = {0, 1, 1, 2, 2};

double revivalBoost(int rarity) { return HeroEditor::revivalBoost(rarity); }
// The words of the lists above as shown: the build and the pools keep the English ones.
QString memoryShown(int type) { return lang::name(kMemoryNames[type]); }
QString slotShown(int slot) {
    switch (slot) {
    case 0: return HeroEditor::tr("Origin");
    case 1: return HeroEditor::tr("Discipline");
    case 2: return HeroEditor::tr("Progress");
    default: return HeroEditor::tr("Special");
    }
}
QString rarityShown(int rarity) {
    switch (rarity) {
    case 0: return HeroEditor::tr("Normal");
    case 1: return HeroEditor::tr("Magic");
    case 2: return HeroEditor::tr("Rare");
    case 3: return HeroEditor::tr("Epic");
    default: return HeroEditor::tr("Ultimate");
    }
}
QString revivalBoostLabel(int rarity) {
    return HeroEditor::tr("Base affix +%1% (Memory Revival)").arg(std::lround(revivalBoost(rarity) * 100 - 100));
}
constexpr int kBestTier[] = {9, 3, 2, 1, 0};

int randomCount(int rarity, int level) {
    return std::min(kRandomMax[rarity], (level >= 20 ? 1 : 0) + (level >= 40 ? 1 : 0));
}

}  // namespace

QString familyKey(const QString& text) {
    static const QRegularExpression number(QStringLiteral("\\(\\s*-?\\d+(?:\\.\\d+)?\\s*[–-]\\s*-?\\d+(?:\\.\\d+)?\\s*\\)|\\d+(?:\\.\\d+)?"));
    QString k = text;
    k.replace(number, "#");
    return k;
}

namespace {

// The key build files saved before the sign and full-stop fix, so their memory affixes still load.
QString legacyFamilyKey(const QString& text) {
    static const QRegularExpression number(QStringLiteral("\\(\\s*-?[\\d.]+\\s*[–-]\\s*-?[\\d.]+\\s*\\)|-?[\\d.]+"));
    QString k = text;
    k.replace(number, "#");
    return k;
}

// Whether a saved row's family is this pool line's: as it is now, as older build files saved it, or with a two-line
// affix's lines joined by a space, as the game log's import names them (item_ids.json; the pool joins them with " | ").
bool sameFamily(const QString& poolText, const QString& family) {
    if (familyKey(poolText) == family || legacyFamilyKey(poolText) == family) return true;
    return familyKey(poolText).replace(" | ", " ") == family;
}

const nlohmann::json& pool(const nlohmann::json& crafting, int memory, const char* kind) {
    static const nlohmann::json empty = nlohmann::json::array();
    const auto& memories = crafting["hero_memories"];
    if (!memories.contains(kMemoryNames[memory]) || !memories[kMemoryNames[memory]].contains(kind)) return empty;
    return memories[kMemoryNames[memory]][kind];
}

const char* kBaseSlot = "Base";

// An affix's tiers in its pool that this rarity can roll.
std::vector<std::pair<int, QString>> poolTiers(const nlohmann::json& rows, int rarity, const QString& family) {
    std::vector<std::pair<int, QString>> tiers;
    for (const auto& a : rows)
        if (familyKey(qs(a.value("text", ""))) == family) {
            const int tier = std::atoi(a.value("tier", "9").c_str());
            if (tier >= kBestTier[rarity]) tiers.emplace_back(tier, qs(a.value("text", "")));
        }
    return tiers;
}

QString formatNumber(double v) {
    QString s = QString::number(v, 'f', 2);
    while (s.endsWith('0')) s.chop(1);
    if (s.endsWith('.')) s.chop(1);
    return s == "-0" ? "0" : s;
}

// A whole value reduced by a base trait slot, rounded to the nearest whole number like the game's other rounding
// (owner: below .5 down, above .5 up; +104% at -60% shows +42%). An exact .5 goes up (owner).
// Unreduced values are kept as they are.
double reducedValue(double v, double scale) {
    if (scale == 1.0) return v;
    return v == std::floor(v) ? std::floor(v * scale + 0.5) : v * scale;
}

// A text with each rolled range ("(39–45)") replaced by its chosen value (the top of the range when none is
// set) times scale. A line without ranges has its first number scaled instead (owner: the base trait memory's
// fixed-value random affixes, e.g. "+104% Spell Critical Strike Rating" -> +42% at -60%).
QString resolveScaled(const QString& text, const std::vector<double>& values, double scale) {
    static const QRegularExpression range(QStringLiteral("\\(\\s*(-?\\d+(?:\\.\\d+)?)\\s*[–-]\\s*(-?\\d+(?:\\.\\d+)?)\\s*\\)"));
    QString out;
    qsizetype last = 0;
    std::size_t i = 0;
    auto it = range.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        const double top = std::max(m.captured(1).toDouble(), m.captured(2).toDouble());
        out += text.mid(last, m.capturedStart() - last);
        out += formatNumber(reducedValue(i < values.size() ? values[i] : top, scale));
        last = m.capturedEnd();
        ++i;
    }
    out += text.mid(last);
    if (i == 0 && scale != 1.0) {
        static const QRegularExpression first(QStringLiteral("\\d+(?:\\.\\d+)?"));
        const auto m = first.match(out);
        if (m.hasMatch()) out.replace(m.capturedStart(), m.capturedLength(), formatNumber(reducedValue(m.captured(0).toDouble(), scale)));
    }
    return out;
}

std::vector<double> valuesOf(const nlohmann::json& j) {
    std::vector<double> v;
    for (const auto& x : j.value("values", nlohmann::json::array())) v.push_back(x.get<double>());
    return v;
}

// Lines as shown, and one with an X for each of its numbers ("+X% additional damage").
QStringList linesShown(QStringList lines) {
    for (QString& l : lines) l = lang::line(l);
    return lines;
}
QString patternShown(const QString& text) { return familyKey(lang::text(text)).replace("#", "X"); }
// A revival's lines (revivalModLines) as shown: the game's text has the first one with its "[Name]" before it.
QStringList revivalShown(const QString& name, QStringList lines) {
    if (lang::english() || lines.isEmpty()) return lines;
    static const QRegularExpression tag(QStringLiteral("^\\[[^\\]]*\\]\\s*"));
    const QString named = "[" + name + "] " + lines.front(), other = lang::line(named);
    lines.front() = name.isEmpty() || other == named ? lines.front() : QString(other).remove(tag);
    return linesShown(lines);
}

// A memory's revival line with its rolled values, or empty.
QString revivalText(const nlohmann::json& memory) {
    if (!memory.contains("revival")) return {};
    return resolveScaled(qs(memory["revival"].value("text", "")), valuesOf(memory["revival"]), 1.0);
}

// "... | Hero Trait Exclusive: Spacetime Witness Youga | Spacetime Illusion": the trait tree a special
// revival line needs, by name; empty for lines any hero can roll.
QString exclusiveTree(const QString& text) {
    const QString key = QStringLiteral("Hero Trait Exclusive:");
    const qsizetype at = text.indexOf(key);
    if (at < 0) return {};
    const QStringList parts = text.mid(at + key.size()).split('|');
    return parts.size() > 1 ? parts.last().trimmed() : QStringLiteral("?");
}

// Calls `onResize` whenever the watched widget is resized.
class ResizeWatcher : public QObject {
public:
    ResizeWatcher(QWidget* watched, std::function<void()> onResize) : QObject(watched), onResize_(std::move(onResize)) {
        watched->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() == QEvent::Resize) onResize_();
        return false;
    }

private:
    std::function<void()> onResize_;
};

} // namespace

HeroEditor::BaseSlot HeroEditor::baseSlotOf(const QString& line) {
    static const QRegularExpression slotPattern(
        QStringLiteral("installed with an? (Normal|Magic|Rare|Epic|Ultimate) or lower (Origin|Discipline|Progress) Memory"));
    static const QRegularExpression cut(QStringLiteral("in this slot(?::| by) (-?\\d+(?:\\.\\d+)?)%"));
    BaseSlot slot;
    const auto m = slotPattern.match(line);
    if (!m.hasMatch()) return slot;
    slot.open = true;
    for (int r = 0; r < 5; ++r)
        if (m.captured(1) == kRarities[r]) slot.maxRarity = r;
    for (int t = 0; t < 3; ++t)
        if (m.captured(2) == kMemorySlots[t]) slot.type = t;
    const auto c = cut.match(line);
    if (c.hasMatch()) slot.factor = std::clamp(1.0 - std::abs(c.captured(1).toDouble()) / 100.0, 0.0, 1.0);
    return slot;
}

QString HeroEditor::scaledAffix(const QString& text, const std::vector<double>& values, double scale) {
    return resolveScaled(text, values, scale);
}

QStringList HeroEditor::revivalModLines(const QString& line) {
    QString text = line;
    text.remove(QRegularExpression(QStringLiteral("^\\[[^\\]]*\\]\\s*")));
    QStringList out;
    for (QString part : text.split(" | ")) {
        part = part.trimmed();
        if (part.startsWith("Hero Trait Exclusive")) break;
        if (!part.isEmpty()) out << part;
    }
    return out;
}

// The attribute curve is a straight line from level 1 to the rarity's cap, rounded to the nearest
// whole number (checked in game at several levels). Other base stats scale from their Ultimate level 50
// value; that is tlidb's top value x 110/90, except Movement Speed (+30%, tlidb already lists the
// Ultimate value) and Damage (+132%; tlidb's +90% is wrong). Minion Damage matches Damage (owner: +132% at 50/50).
// Memory Revival's boost to the base affix: +60% on an Ultimate memory (owner, 2026-10-31), +30% on an Epic one (owner,
// 2026-11-20) and on Normal, Magic and Rare ones (owner, 2026-11-20: count them as 30%).
double HeroEditor::revivalBoost(int rarity) { return rarity == 4 ? 1.6 : 1.3; }

namespace {
// The game's base stat table (memory_base_stats.json): tlidb text -> per rarity, the value at level 1 .. cap.
nlohmann::json& baseStatTable() {
    static nlohmann::json table = nlohmann::json::object();
    return table;
}
} // namespace

void HeroEditor::setBaseStatTable(const nlohmann::json& table) {
    baseStatTable() = table.is_object() ? table : nlohmann::json::object();
}

// tli-dps-calc's table (memory_base_stats.json) when it has the stat (2026-12-02: it matches the owner's 22 in-game readings, rounded to whole
// numbers as the game shows them), else the curve below.
double HeroEditor::baseStatValue(const std::string& statText, int rarity, int level) {
    rarity = std::clamp(rarity, 0, 4);
    level = std::clamp(level, 1, kCap[rarity]);
    if (const auto& table = baseStatTable(); table.contains(statText)) {
        const auto& rows = table[statText];
        if (rows.is_array() && rarity < static_cast<int>(rows.size()) && rows[rarity].is_array() &&
            level <= static_cast<int>(rows[rarity].size()) && rows[rarity][level - 1].is_number())
            return std::floor(rows[rarity][level - 1].get<double>() + 0.5);
    }
    const double curve = kStart[rarity] + (kMax[rarity] - kStart[rarity]) * (level - 1) / (kCap[rarity] - 1);
    static const QRegularExpression number(QStringLiteral("\\d+(?:\\.\\d+)?"));
    const QString text = qs(statText);
    const double top = number.match(text).captured(0).toDouble();
    double ultimate50 = top * 110.0 / 90.0;
    if (text.contains("Movement Speed")) ultimate50 = top;
    else if (text.contains("damage", Qt::CaseInsensitive)) ultimate50 = 132.0;
    return std::round(ultimate50 * curve / 110.0);
}

HeroEditor::HeroEditor(const nlohmann::json& traitData, const nlohmann::json& crafting, QWidget* parent)
    : QWidget(parent), traitData_(traitData), crafting_(crafting) {
    dpsAsker_ = new DpsAsker(this);
    dpsAsker_->done = [this] {
        if (!cardTrait_.isEmpty() && card_->isVisible()) showTraitCard(cardTrait_);
    };
    setBaseStatTable(crafting_.value("memory_base_stats", nlohmann::json::object()));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    // The pickers behind the board: the board's clicks set them, and their handlers keep the build's picks.
    auto* model = new QWidget(this);
    model->hide();
    auto* heroForm = new QFormLayout(model);
    hero_ = new QComboBox;
    tree_ = new QComboBox;
    baseTrait_ = new QLabel;
    heroForm->addRow("Hero", hero_);
    heroForm->addRow("Trait tree", tree_);
    heroForm->addRow("Base trait", baseTrait_);
    for (int i = 0; i < 3; ++i) {
        auto* row = new QHBoxLayout;
        picks_[i] = new QComboBox;
        picksB_[i] = new QComboBox;   // second choice, for trees whose level groups split in two
        pickLevels_[i] = new QLabel;
        row->addWidget(picks_[i], 1);
        row->addWidget(picksB_[i], 1);
        row->addWidget(pickLevels_[i]);
        heroForm->addRow(QString("Level %1 (%2)").arg(kPickLevels[i], kMemorySlots[i]), row);
    }

    std::set<std::string> heroes;
    for (const auto& t : traitData_) heroes.insert(t.value("hero", ""));
    // Shown as "Escapist | Bing"; tlidb's key ("Escapist|Pin") stays the item data. tlidb names Bing "Pin".
    for (const auto& h : heroes) {
        QString shown = qs(h);
        shown.replace("|Pin", "|Bing");
        shown.replace(QRegularExpression(R"(\s*\|\s*)"), " | ");
        hero_->addItem(shown, qs(h));
    }

    connect(hero_, &QComboBox::currentIndexChanged, this, [this] {
        if (updating_ || !build_) return;
        (*build_)["hero"] = hero_->currentData().toString().toStdString();
        refreshTrees();
        (*build_)["traits"]["tree"] = tree_->currentData().toString().toStdString();
        (*build_)["traits"]["picks"] = nlohmann::json::array({"", "", ""});
        (*build_)["traits"]["picks_b"] = nlohmann::json::array({"", "", ""});
    (*build_)["traits"].erase("extra_pick");
        writeTraits();
        refreshPicks();
        refreshRevival(true);
        openGroup_ = -1;
        applyTheme();
        refreshScent();
        emit changed();
    });
    connect(tree_, &QComboBox::currentIndexChanged, this, [this] {
        if (updating_ || !build_) return;
        (*build_)["traits"]["tree"] = tree_->currentData().toString().toStdString();
        (*build_)["traits"]["picks"] = nlohmann::json::array({"", "", ""});
        (*build_)["traits"]["picks_b"] = nlohmann::json::array({"", "", ""});
    (*build_)["traits"].erase("extra_pick");
        writeTraits();
        refreshPicks();
        refreshRevival(true);
        openGroup_ = -1;
        applyTheme();
        refreshScent();
        emit changed();
    });
    for (int i = 0; i < 3; ++i)
        connect(picks_[i], &QComboBox::currentIndexChanged, this, [this, i] {
            if (updating_ || !build_) return;
            nlohmann::json& picks = (*build_)["traits"]["picks"];
            picks[i] = picks_[i]->currentData().toString().toStdString();
            writeTraits();
            refreshPicks();   // later picks may no longer be reachable
            emit changed();
        });
    for (int i = 0; i < 3; ++i)
        connect(picksB_[i], &QComboBox::currentIndexChanged, this, [this, i] {
            if (updating_ || !build_) return;
            (*build_)["traits"]["picks_b"][i] = picksB_[i]->currentData().toString().toStdString();
            writeTraits();
            refreshBoard();   // the group's hex shows the trait picked from its orbs (owner, 2026-10-31)
            emit changed();
        });

    // The page, as the game's Hero Trait screen.
    page_ = new QWidget;
    page_->setObjectName("heroPage");
    page_->setAttribute(Qt::WA_StyledBackground);
    auto* pageLayout = new QVBoxLayout(page_);
    pageTabs_ = new QTabBar;
    pageTabs_->addTab(tr("Hero Trait"));
    pageTabs_->addTab(tr("Scent Bottle"));
    pageTabs_->setTabVisible(1, false);
    pageTabs_->setDrawBase(false);
    pageTabs_->setExpanding(false);
    pageTabs_->setStyleSheet("QTabBar::tab { background: transparent; color: #e8e4dc; padding: 8px 24px; font-weight: bold; }"
                             "QTabBar::tab:selected { background: #e8b030; color: #1b1916; }");
    pageLayout->addWidget(pageTabs_);
    pages_ = new QStackedWidget;
    auto* traitPage = new QWidget;
    traitPage_ = traitPage;
    new ResizeWatcher(traitPage, [this] { fitPortrait(); });
    auto* traitRow = new QHBoxLayout(traitPage);
    auto* left = new QVBoxLayout;
    auto* change = new QPushButton(tr("Change Hero"));
    stylePrimaryButton(change);
    connect(change, &QPushButton::clicked, this, [this] {
        QDialog* d = changeHeroDialog();
        if (d->exec() == QDialog::Accepted) chooseTree(d->property("tree").toString());
        d->deleteLater();
    });
    left->addWidget(change, 0, Qt::AlignLeft);
    left->addSpacing(8);
    portrait_ = new QLabel;
    portrait_->setObjectName("heroPortrait");
    portrait_->setMinimumSize(150, 170);
    portrait_->setMaximumSize(300, 340);
    portrait_->setAlignment(Qt::AlignCenter);
    left->addWidget(portrait_);
    heroName_ = new QLabel;
    QFont nameFont = heroName_->font();
    nameFont.setPointSizeF(nameFont.pointSizeF() * 2.0);
    heroName_->setFont(nameFont);
    heroName_->setStyleSheet("color: #ece8e2;");
    heroName_->setWordWrap(true);
    heroName_->setMaximumWidth(300);
    treeName_ = new QLabel;
    QFont treeFont = treeName_->font();
    treeFont.setPointSizeF(treeFont.pointSizeF() * 1.25);
    treeName_->setFont(treeFont);
    treeName_->setStyleSheet("color: #b8b2c4;");
    left->addWidget(heroName_);
    left->addWidget(treeName_);
    left->addStretch();
    traitRow->addLayout(left);
    auto* boardColumn = new QVBoxLayout;
    auto* resetRow = new QHBoxLayout;
    resetRow->addStretch();
    reset_ = new QPushButton(tr("Reset All"));
    reset_->setToolTip(tr("Unpick every trait (the base trait stays)"));
    theme::onChange(reset_, [b = reset_] {   // the Hero page's colours in every theme; corners follow the App style
        b->setStyleSheet(QString("QPushButton { background: rgba(255,255,255,30); color: #f0ecf4; border: 1px solid "
                                 "rgba(255,255,255,90); border-radius: %1px; padding: 8px 30px; } QPushButton:hover { background: "
                                 "rgba(255,255,255,55); }")
                             .arg(theme::radiusSmall()));
    });
    connect(reset_, &QPushButton::clicked, this, &HeroEditor::resetTraits);
    resetRow->addWidget(reset_);
    boardColumn->addLayout(resetRow);
    board_ = new TraitBoard;
    connect(board_, &TraitBoard::clicked, this, &HeroEditor::boardClicked);
    connect(board_, &TraitBoard::hovered, this, &HeroEditor::boardHovered);
    boardColumn->addWidget(board_, 1);
    traitRow->addLayout(boardColumn, 1);
    pages_->addWidget(traitPage);
    scentPage_ = new QWidget;
    auto* scentLayout = new QVBoxLayout(scentPage_);
    scentBody_ = new QWidget;
    new QHBoxLayout(scentBody_);
    scentLayout->addWidget(scentBody_, 1);
    pages_->addWidget(scentPage_);
    pageLayout->addWidget(pages_, 1);
    connect(pageTabs_, &QTabBar::currentChanged, this, [this](int index) {
        pages_->setCurrentIndex(index);
        if (index == 1) refreshScent();
    });
    layout->addWidget(page_);

    // The hover card for traits and memories.
    // Transparent to the mouse: a card under the pointer would take the hover off the slot it shows, hide itself,
    // give the hover back and show again (owner, 2026-10-31: the Progress slot flickered).
    auto* cardFrame = new QFrame(this, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowTransparentForInput);
    cardFrame->setObjectName("heroCard");
    roundHoverCard(cardFrame);
    keywords::holdable(cardFrame);
    cardFrame->setFixedWidth(400);
    auto* cardLayout = new QVBoxLayout(cardFrame);
    cardLayout->setContentsMargins(14, 12, 14, 12);
    cardLayout->setSpacing(6);
    cardFrame->hide();
    card_ = cardFrame;

    for (int i = 0; i < 4; ++i) {
        MemoryPanel& p = panels_[i];
        p.revival = new QComboBox;
        p.revival->setObjectName(QString("revival%1").arg(i));
        p.revival->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        p.revival->setMinimumContentsLength(40);
        makeSearchable(p.revival);
        p.revivalTier = new QComboBox;
        p.revivalTier->setObjectName(QString("revivalTier%1").arg(i));
        p.revivalRoll = new RollEditor;
        p.revivalRoll->showInLanguage();
        p.revivalNote = new QLabel;
        p.revivalNote->setWordWrap(true);
        p.kind = new QComboBox;
        p.kind->addItems({tr("Built from its pools"), tr("Custom affixes")});
        p.poolPage = new QWidget;   // Memory Upgrade's rarity tiles, level and base stat (laid out by buildEnhancing)
        p.rarity = new QComboBox;
        for (int r = 0; r < 5; ++r) p.rarity->addItem(rarityShown(r));
        p.rarity->setCurrentIndex(4);
        p.level = new QSpinBox;
        p.level->setRange(1, 50);
        p.baseStat = new QComboBox;
        p.baseValue = new QLabel;
        p.baseBoost = new QCheckBox(revivalBoostLabel(4));
        fillBaseStats(i);
        for (int f = 0; f < 2; ++f) {
            p.fixed[f] = {new QComboBox, new QComboBox, new RollEditor};
            p.fixed[f].roll->showInLanguage();
            makeSearchable(p.fixed[f].family);
        }
        for (int f = 0; f < 2; ++f) {
            AffixRow& r = p.random[f];
            r = {new QComboBox, new QComboBox, new RollEditor};
            // In the base trait slot the line shows the reduced value, as the base stat's does.
            r.roll->setPreviewFormat([this, i](const QString& text, const std::vector<double>& values) {
                return lang::text(resolveScaled(text, values, i == 3 ? baseSlot().factor : 1.0));
            });
            makeSearchable(r.family);
        }
        p.customPage = new QWidget;
        auto* custom = new QFormLayout(p.customPage);
        p.customLines = new QPlainTextEdit;
        p.customLevel = new QSpinBox;
        p.customLevel->setRange(1, 5);
        custom->addRow(tr("Affixes"), p.customLines);
        custom->addRow(tr("Trait level it gives"), p.customLevel);
        p.summary = new QLabel;
        p.summary->setWordWrap(true);
        buildEnhancing(i);

        auto edited = [this, i] {
            if (!updating_) memoryEdited(i);
        };
        // An affix picks its best tier; the tier box then picks the exact line.
        connect(p.revival, &QComboBox::currentIndexChanged, this, [this, i] {
            if (updating_ || !build_) return;
            fillRevivalTiers(i, QString());
            applyRevival(i, panels_[i].revivalTier->currentData().toString());
        });
        connect(p.revivalTier, &QComboBox::currentIndexChanged, this, [this, i] {
            if (updating_ || !build_) return;
            applyRevival(i, panels_[i].revivalTier->currentData().toString());
        });
        connect(p.revivalRoll, &RollEditor::changed, this, [this, i] {
            if (updating_ || !build_ || !memory(i).contains("revival")) return;
            memory(i)["revival"]["values"] = panels_[i].revivalRoll->values();
            memoryEdited(i);
            syncBaseSlot();   // the base slot's reduction may have changed
            emit changed();
        });
        connect(p.kind, &QComboBox::currentIndexChanged, this, [this, i] {
            if (updating_) return;
            memoryEdited(i);
            showMemory(i);
        });
        connect(p.rarity, &QComboBox::currentIndexChanged, this, [this, i] {
            if (updating_) return;
            panels_[i].level->setMaximum(kCap[panels_[i].rarity->currentIndex()]);
            panels_[i].baseBoost->setText(revivalBoostLabel(panels_[i].rarity->currentIndex()));
            refreshAffixRows(i);
            memoryEdited(i);
        });
        connect(p.level, &QSpinBox::valueChanged, this, [this, i] {
            if (updating_) return;
            refreshAffixRows(i);
            memoryEdited(i);
        });
        connect(p.baseStat, &QComboBox::currentIndexChanged, this, edited);
        connect(p.baseBoost, &QCheckBox::toggled, this, [this, i] {
            if (updating_) return;
            refreshAffixRows(i);
            memoryEdited(i);
        });
        for (AffixRow* r : {&p.fixed[0], &p.fixed[1], &p.random[0], &p.random[1]}) {
            connect(r->family, &QComboBox::currentIndexChanged, this, [this, i] {
                if (updating_) return;
                refreshAffixRows(i);
                memoryEdited(i);
            });
            connect(r->tier, &QComboBox::currentIndexChanged, this, [this, i] {
                if (updating_) return;
                refreshAffixRows(i);
                memoryEdited(i);
            });
            connect(r->roll, &RollEditor::changed, this, edited);
        }
        connect(p.customLines, &QPlainTextEdit::textChanged, this, edited);
        connect(p.customLevel, &QSpinBox::valueChanged, this, edited);
    }
}

// The Memory Enhancing window of slot i, as the game's: the memory's card on the left (click an affix to change it),
// Memory Revival under it; Memory Upgrade (rarity, level, base stat) and Memory Reconstruction (the affixes the
// selected one can become, with their best tier) on the right. Materials, costs and Auto-Reconstruct are left out
// (owner, 2026-10-31).
void HeroEditor::buildEnhancing(int i) {
    MemoryPanel& p = panels_[i];
    auto* d = new QDialog(this);
    enhancing_[i] = d;
    d->setWindowTitle(tr("Memory Enhancing: %1").arg(slotShown(i)));
    auto* column = new QVBoxLayout(d);
    auto* row = new QHBoxLayout;
    column->addLayout(row, 1);
    enhanceDps_[i] = new DpsStrip;   // shown once the editor has a DPS function
    enhanceDps_[i]->setTitle(tr("DPS with this memory"));
    enhanceDps_[i]->setBaseOnShow(tr("Before these changes"));
    column->addWidget(enhanceDps_[i]);
    buildEnhancingUndo(i, column);
    auto* left = new QVBoxLayout;
    auto* cardFrame = new QFrame;
    cardFrame->setObjectName("enhanceCard");
    cardFrame->setFixedWidth(440);
    cardFrame->setStyleSheet("#enhanceCard { background: #24221f; border: 1px solid #4a453d; }"
                             "#enhanceCard QLabel { color: #ece6da; }");
    auto* cardLayout = new QVBoxLayout(cardFrame);
    cardLayout->setContentsMargins(0, 0, 0, 10);
    cardLayout->setSpacing(4);
    enhanceCard_[i] = cardFrame;
    left->addWidget(cardFrame);
    // Memory Revival: the three main slots (a revival opens the Special slot, which carries none itself).
    revivalBoxes_[i] = new QWidget;
    auto* revivalLayout = new QVBoxLayout(revivalBoxes_[i]);
    revivalLayout->setContentsMargins(0, 0, 0, 0);
    auto* revivalRow = new QHBoxLayout;
    revivalRow->addWidget(p.revival, 1);
    revivalRow->addWidget(p.revivalTier);
    revivalLayout->addLayout(revivalRow);
    revivalLayout->addWidget(p.revivalRoll);
    revivalLayout->addWidget(p.revivalNote);
    revivalLayout->addWidget(p.baseBoost);   // Revival's base affix boost (owner, 2026-10-31)
    auto* revivalButton = new QPushButton(tr("Memory Revival"));
    revivalButton->setCheckable(true);
    theme::onChange(revivalButton, [revivalButton] {
        revivalButton->setStyleSheet(QString("QPushButton { background: #1d3f8a; color: #eef2ff; border: 1px solid #6a8ee8; "
                                             "border-radius: %1px; padding: 6px 16px; } QPushButton:checked { background: #2c5cc8; }")
                                         .arg(theme::radiusSmall()));
    });
    connect(revivalButton, &QPushButton::toggled, revivalBoxes_[i], &QWidget::setVisible);
    revivalBoxes_[i]->setVisible(false);
    left->addWidget(revivalButton, 0, Qt::AlignLeft);
    revivalButton->setVisible(i < 3);   // once it has a parent, or it opens as its own window
    left->addWidget(revivalBoxes_[i]);
    left->addStretch();
    row->addLayout(left);

    auto* right = new QVBoxLayout;
    auto* tabs = new QTabBar;
    tabs->addTab(tr("Memory Upgrade"));
    tabs->addTab(tr("Memory Reconstruction"));
    tabs->setDrawBase(false);
    tabs->setExpanding(false);
    tabs->setStyleSheet("QTabBar::tab { background: #2a2a2a; color: #f0f0f0; padding: 8px 18px; font-weight: bold; }"
                        "QTabBar::tab:selected { background: #f6d21e; color: #141414; }");
    right->addWidget(tabs);
    enhanceTabs_[i] = new QStackedWidget;
    // Memory Upgrade (owner, 2026-10-31): the rarity as five memory tiles in their colours, the Enhancement Level as a
    // big box with - and +, the base stat. The trait level and base value are on the card; custom affixes are not
    // offered (an older build's typed memory can be turned into a crafted one).
    auto* upgrade = new QWidget;
    auto* upgradeLayout = new QVBoxLayout(upgrade);
    auto* pool = new QVBoxLayout(p.poolPage);
    pool->setContentsMargins(0, 0, 0, 0);
    pool->addWidget(new QLabel(tr("<b>Rarity</b>")));
    auto* rarityRow = new QHBoxLayout;
    for (int r = 0; r < 5; ++r) {
        auto* tile = new ItemTile;
        tile->setDraggable(false);
        tile->setToolTip(rarityShown(r));
        rarityTiles_[i][r] = tile;
        connect(tile, &ItemTile::clicked, this, [this, i, r] {
            if (i == 3 && r > baseSlot().maxRarity) return;   // above the Special slot's rarity
            if (panels_[i].rarity->currentIndex() != r) panels_[i].rarity->setCurrentIndex(r);
        });
        rarityRow->addWidget(tile);
    }
    rarityRow->addStretch();
    pool->addLayout(rarityRow);
    pool->addSpacing(10);
    pool->addWidget(new QLabel(tr("<b>Enhancement Level</b>")));
    auto* levelRow = new QHBoxLayout;
    auto* minus = new QPushButton(QString::fromUtf8("−"));
    auto* plus = new QPushButton("+");
    for (QPushButton* b : {minus, plus}) {
        b->setFixedSize(48, 48);
        QFont f = b->font();
        f.setPointSizeF(f.pointSizeF() * 2.0);
        f.setBold(true);
        b->setFont(f);
    }
    p.level->setButtonSymbols(QAbstractSpinBox::NoButtons);
    p.level->setAlignment(Qt::AlignCenter);
    p.level->setFixedSize(96, 48);
    QFont levelFont = p.level->font();
    levelFont.setPointSizeF(levelFont.pointSizeF() * 2.2);
    levelFont.setBold(true);
    p.level->setFont(levelFont);
    p.level->setToolTip(tr("Type a level, or use - and +"));
    connect(minus, &QPushButton::clicked, p.level, [level = p.level] { level->stepBy(-1); });
    connect(plus, &QPushButton::clicked, p.level, [level = p.level] { level->stepBy(1); });
    levelCap_[i] = new QLabel;
    QFont capFont = levelCap_[i]->font();
    capFont.setPointSizeF(capFont.pointSizeF() * 1.4);
    levelCap_[i]->setFont(capFont);
    levelRow->addWidget(minus);
    levelRow->addWidget(p.level);
    levelRow->addWidget(plus);
    levelRow->addWidget(levelCap_[i]);
    levelRow->addStretch();
    pool->addLayout(levelRow);
    pool->addSpacing(10);
    pool->addWidget(new QLabel(tr("<b>Base Stat</b>")));
    pool->addWidget(p.baseStat);
    upgradeLayout->addWidget(p.poolPage);
    // An older build's memory kept as typed affixes: shown on the card, and can become a crafted one.
    customNote_[i] = new QWidget;
    auto* customLayout = new QVBoxLayout(customNote_[i]);
    customLayout->setContentsMargins(0, 0, 0, 0);
    auto* customText = new QLabel(tr("This memory was kept as typed affixes (an older build file). Craft it from its pools to "
                                  "pick its rarity, level and affixes."));
    customText->setWordWrap(true);
    customLayout->addWidget(customText);
    auto* craft = new QPushButton(tr("Craft it from its pools"));
    connect(craft, &QPushButton::clicked, this, [this, i] { panels_[i].kind->setCurrentIndex(0); });
    customLayout->addWidget(craft, 0, Qt::AlignLeft);
    upgradeLayout->addWidget(customNote_[i]);
    upgradeLayout->addStretch();
    // The pickers behind it: kind, rarity box, the typed affixes, the summary and base value lines.
    auto* hiddenUpgrade = new QWidget(d);
    hiddenUpgrade->hide();
    auto* hiddenLayout = new QVBoxLayout(hiddenUpgrade);
    for (QWidget* w : {static_cast<QWidget*>(p.kind), static_cast<QWidget*>(p.rarity), p.customPage,
                       static_cast<QWidget*>(p.summary), static_cast<QWidget*>(p.baseValue)})
        hiddenLayout->addWidget(w);
    enhanceTabs_[i]->addWidget(upgrade);
    auto* rebuild = new QWidget;
    auto* rebuildLayout = new QVBoxLayout(rebuild);
    rebuildLayout->addWidget(new QLabel(tr("Replace the selected affix with another (click one on the card to select it)")));
    possibleSearch_[i] = new QLineEdit;
    possibleSearch_[i]->setPlaceholderText(tr("Search the possible affixes"));
    possibleSearch_[i]->setClearButtonEnabled(true);
    connect(possibleSearch_[i], &QLineEdit::textChanged, this, [this, i] { refreshEnhancing(i); });
    rebuildLayout->addWidget(possibleSearch_[i]);
    auto* head = new QHBoxLayout;
    head->addWidget(new QLabel(tr("<b>Possible Affixes</b>")));
    head->addStretch();
    head->addWidget(new QLabel(tr("<b>Highest Tier</b>")));
    rebuildLayout->addLayout(head);
    possible_[i] = new QListWidget;
    possible_[i]->setLayoutDirection(Qt::LeftToRight);
    possible_[i]->setIconSize(QSize(34, 20));
    connect(possible_[i], &QListWidget::itemClicked, this, [this, i](QListWidgetItem* item) {
        reconstruct(i, item->data(Qt::UserRole).toString());
    });
    rebuildLayout->addWidget(possible_[i], 1);
    rebuildLayout->addWidget(new QLabel(tr("Tier")));
    tierRow_[i] = new QWidget;
    new QHBoxLayout(tierRow_[i]);
    tierRow_[i]->layout()->setContentsMargins(0, 0, 0, 0);
    rebuildLayout->addWidget(tierRow_[i]);
    // Each affix's roll, shown for the selected one.
    AffixRow* rows[] = {&p.fixed[0], &p.fixed[1], &p.random[0], &p.random[1]};
    auto* combos = new QWidget(d);
    combos->hide();
    auto* comboLayout = new QVBoxLayout(combos);
    for (int r = 0; r < 4; ++r) {
        rollBoxes_[i][r] = new QWidget;
        auto* box = new QVBoxLayout(rollBoxes_[i][r]);
        box->setContentsMargins(0, 0, 0, 0);
        box->addWidget(rows[r]->roll);
        rebuildLayout->addWidget(rollBoxes_[i][r]);
        comboLayout->addWidget(rows[r]->family);
        comboLayout->addWidget(rows[r]->tier);
    }
    enhanceTabs_[i]->addWidget(rebuild);
    connect(tabs, &QTabBar::currentChanged, enhanceTabs_[i], &QStackedWidget::setCurrentIndex);
    tabs->setCurrentIndex(1);
    enhanceTabs_[i]->setCurrentIndex(1);
    right->addWidget(enhanceTabs_[i], 1);
    row->addLayout(right, 1);
    d->resize(1040, 660);
}

// Base stat options of a panel's memory type, listed by name ("Max Life"); the value comes from rarity and
// level. The tlidb text is the item data.
void HeroEditor::fillBaseStats(int i) {
    QComboBox* box = panels_[i].baseStat;
    const bool wasUpdating = updating_;
    updating_ = true;
    box->clear();
    for (const auto& b : pool(crafting_, memoryType(i), "Base Stats")) {
        const QString text = qs(b.value("text", ""));
        QString name = text;
        name.remove(QRegularExpression(R"(^[+-]?\d+(?:\.\d+)?%?\s*)"));
        if (!name.isEmpty()) name[0] = name[0].toUpper();
        // Another language bends the words round the number ("+90 к силе"): there it stays, as an X.
        box->addItem(lang::english() ? name : patternShown(text), text);
    }
    updating_ = wasUpdating;
}

int HeroEditor::memoryType(int i) const { return i < 3 ? i : baseSlot().type; }

// The base trait slot opened by the build's revived memory, if any.
HeroEditor::BaseSlot HeroEditor::baseSlot() const { return build_ ? baseSlotIn(*build_) : BaseSlot{}; }

HeroEditor::BaseSlot HeroEditor::baseSlotIn(const nlohmann::json& build) {
    if (!build.contains("hero_memories")) return {};
    const auto& memories = build["hero_memories"];
    for (std::size_t i = 0; i < 3 && i < memories.size(); ++i)
        if (memories[i].contains("revival")) return baseSlotOf(revivalText(memories[i]));
    return {};
}

// Sets (or with an empty text clears) a memory's revival line, then the lines and base slot it affects.
void HeroEditor::applyRevival(int i, const QString& text) {
    const bool wasUpdating = updating_;
    updating_ = true;
    panels_[i].revivalRoll->setText(text);
    updating_ = wasUpdating;
    if (text.isEmpty()) memory(i).erase("revival");
    else memory(i)["revival"] = {{"text", text.toStdString()}, {"values", panels_[i].revivalRoll->values()}};
    memoryEdited(i);
    syncBaseSlot(true);
    refreshRevival(false);
    emit changed();
}

// The revival lines this memory can take, one entry per affix (its tiers share the family key): every
// Revived Affix, plus the Special ones any hero can roll or that are exclusive to this trait tree.
std::vector<HeroEditor::RevivalFamily> HeroEditor::revivalFamilies() const {
    const QString tree = qs((*build_)["traits"].value("tree", "")).replace('_', ' ');
    std::vector<RevivalFamily> out;
    for (const auto& a : crafting_.value("memory_revival", nlohmann::json::array())) {
        const QString text = qs(a.value("text", ""));
        const QString only = exclusiveTree(text);
        if (!only.isEmpty() && only.compare(tree, Qt::CaseInsensitive) != 0) continue;
        const QString key = familyKey(text);
        auto f = std::find_if(out.begin(), out.end(), [&](const RevivalFamily& r) { return r.key == key; });
        if (f == out.end()) {
            RevivalFamily r{key, {}, {}, 2};
            const BaseSlot slot = baseSlotOf(text);
            static const QRegularExpression name(QStringLiteral("^\\[([^\\]]*)\\]"));
            const QString tag = name.match(text).captured(1);
            if (slot.open) {
                r.group = 0;
                static const QRegularExpression cut(QStringLiteral("in this slot(?::| by) \\(?(-?\\d+(?:\\.\\d+)?)(?:\\s*[–-]\\s*(-?\\d+(?:\\.\\d+)?)\\))?%"));
                const auto c = cut.match(text);
                QString reduced = c.captured(1).remove('-');
                if (!c.captured(2).isEmpty()) reduced = QString(c.captured(2)).remove('-') + "-" + reduced;
                r.label = tr("Base trait slot: %1 or lower %2 Memory, base stat and random affixes reduced %3%")
                              .arg(rarityShown(slot.maxRarity), slotShown(slot.type), reduced);
                if (!tag.isEmpty()) r.label = lang::name(tag) + " - " + r.label;
            } else {
                r.group = only.isEmpty() ? 2 : 1;
                r.label = familyKey(revivalShown(tag, revivalModLines(text)).join("  |  ")).replace("#", "X");
                if (!tag.isEmpty()) r.label = "[" + lang::name(tag) + "] " + r.label;
            }
            out.push_back(r);
            f = out.end() - 1;
        }
        f->tiers << text;
    }
    std::stable_sort(out.begin(), out.end(), [](const RevivalFamily& a, const RevivalFamily& b) { return a.group < b.group; });
    return out;
}

// The tier box for the chosen affix: its lines in tlidb's order (best first, as tlidb lists them),
// labelled by their values; hidden when the affix has one tier. Keeps `current` when it is one of them.
void HeroEditor::fillRevivalTiers(int i, const QString& current) {
    MemoryPanel& p = panels_[i];
    const bool wasUpdating = updating_;
    updating_ = true;
    p.revivalTier->clear();
    const QString key = p.revival->currentData().toString();
    static const QRegularExpression number(QStringLiteral("\\(\\s*-?\\d+(?:\\.\\d+)?\\s*[–-]\\s*-?\\d+(?:\\.\\d+)?\\s*\\)|-?\\d+(?:\\.\\d+)?"));
    for (const RevivalFamily& f : revivalFamilies())
        if (!key.isEmpty() && f.key == key)
            for (const QString& text : f.tiers) {
                QStringList values;
                for (auto it = number.globalMatch(revivalModLines(text).join(" ")); it.hasNext();) {
                    QString v = it.next().captured(0);
                    v.remove('(').remove(')');
                    values << v;
                }
                p.revivalTier->addItem(values.join(" / "), text);
            }
    if (p.revivalTier->count() == 0 && !current.isEmpty()) p.revivalTier->addItem(tr("Saved"), current);
    p.revivalTier->setCurrentIndex(std::max(0, p.revivalTier->findData(current)));
    p.revivalTier->setVisible(p.revivalTier->count() > 1);
    updating_ = wasUpdating;
}

// Revival boxes: grouped affixes with their tiers. Only one memory may be revived (owner); the others'
// boxes are locked while one is.
void HeroEditor::refreshRevival(bool lists) {
    const bool wasUpdating = updating_;
    updating_ = true;
    const std::vector<RevivalFamily> families = lists ? revivalFamilies() : std::vector<RevivalFamily>{};
    const QString groups[] = {tr("Opens a base trait slot"), tr("For this trait tree only"), tr("Other revival affixes")};
    for (int i = 0; i < 3; ++i) {
        MemoryPanel& p = panels_[i];
        const nlohmann::json& m = memory(i);
        const QString current = m.contains("revival") ? qs(m["revival"].value("text", "")) : QString();
        if (lists) {
            p.revival->clear();
            p.revival->addItem(tr("(None)"), QString());
            auto* model = qobject_cast<QStandardItemModel*>(p.revival->model());
            int group = -1;
            for (const RevivalFamily& f : families) {
                if (f.group != group) {   // section heading, not selectable
                    group = f.group;
                    p.revival->addItem(QString("--- %1 ---").arg(groups[group]));
                    if (model) model->item(p.revival->count() - 1)->setFlags(Qt::NoItemFlags);
                }
                p.revival->addItem(f.label, f.key);
                p.revival->setItemData(p.revival->count() - 1, lang::text(f.tiers.front()), Qt::ToolTipRole);
            }
            int index = current.isEmpty() ? 0 : p.revival->findData(familyKey(current));
            if (index < 0) {   // saved line for another trait tree: kept, but flagged
                p.revival->addItem(tr("(Other trait tree) ") + revivalShown(QString(), revivalModLines(current)).join("  |  "), familyKey(current));
                index = p.revival->count() - 1;
            }
            p.revival->setCurrentIndex(index);
            fillRevivalTiers(i, current);
            if (index == p.revival->count() - 1 && !current.isEmpty() && p.revivalTier->findData(current) < 0) {
                p.revivalTier->clear();
                p.revivalTier->addItem(tr("Saved"), current);
            }
            p.revivalRoll->setText(current, m.contains("revival") ? valuesOf(m["revival"]) : std::vector<double>{});
        }
        p.revivalRoll->setVisible(!current.isEmpty());
        // Any memory can be revived (owner, 2026-10-31: several can be crafted and kept); only one revived memory can
        // be worn, which wearing a memory checks. Two worn ones are flagged here.
        int other = -1;
        for (int s = 0; s < 3 && other < 0; ++s)
            if (s != i && memory(s).contains("revival")) other = s;
        QString note;
        if (other >= 0 && !current.isEmpty())
            note = tr("The %1 memory is revived too. Only one revived memory can be worn: take one of them off "
                           "(it stays in the inventory).")
                       .arg(slotShown(other));
        else if (other >= 0)
            note = tr("The worn %1 memory is revived. You can revive this one as well, then take one of them off: only "
                           "one revived memory can be worn.")
                       .arg(slotShown(other));
        p.revival->setEnabled(true);
        p.revivalTier->setEnabled(true);
        p.revivalNote->setText(note);
        p.revivalNote->setStyleSheet(other >= 0 && !current.isEmpty() ? "color: " + theme::current().error.name() + ";" : QString());
        p.revivalNote->setVisible(!note.isEmpty());
    }
    updating_ = wasUpdating;
}

// What goes in the base trait slot when a revival line opens it, worn there.
nlohmann::json HeroEditor::openedSlotEntry(const BaseSlot& slot, bool picked) {
    nlohmann::json entry = {{"slot", kBaseSlot}, {"name", kMemoryNames[slot.type]}, {"lines", nlohmann::json::array()},
                            {"trait_level_bonus", 1},
                            {"memory", {{"rarity", slot.maxRarity}, {"level", 1}, {"base", 0},
                                        {"fixed", nlohmann::json::array()}, {"random", nlohmann::json::array()}}}};
    // A build opened, imported or loaded from a share code with the revival but no memory in the slot keeps it
    // empty (owner, 2026-11-01: a spare memory from the inventory was put in unasked).
    if (!picked) entry.erase("memory");
    // A spare memory of the slot's type (newest first) goes in rather than a new one.
    if ((*build_)["memory_equipped"].is_object()) (*build_)["memory_equipped"].erase(kBaseSlot);
    nlohmann::json& inv = inventory();
    for (auto it = inv.rbegin(); picked && it != inv.rend(); ++it) {
        const long long id = it->value("id", 0LL);
        bool worn = false;
        for (int s = 0; s < 3; ++s) worn = worn || equippedId(s) == id;
        if (worn || it->value("name", "") != kMemoryNames[slot.type] || it->contains("revival") ||
            (it->contains("memory") && (*it)["memory"].value("rarity", 4) > slot.maxRarity))
            continue;
        entry = *it;
        entry.erase("id");
        entry["slot"] = kBaseSlot;
        (*build_)["memory_equipped"][kBaseSlot] = id;
        break;
    }
    return entry;
}

// Adds, retypes or removes the 4th (base trait) memory to match the revival line, then recomputes its lines.
void HeroEditor::syncBaseSlot(bool picked) {
    nlohmann::json& memories = (*build_)["hero_memories"];
    const BaseSlot slot = baseSlot();
    if (!slot.open) {
        while (memories.size() > 3) memories.erase(memories.size() - 1);
        if ((*build_)["memory_equipped"].is_object()) (*build_)["memory_equipped"].erase(kBaseSlot);
        showBaseTab();
        refreshPicks();
        return;
    }
    if (memories.size() < 4 || memories[3].value("name", "") != kMemoryNames[slot.type]) {
        const nlohmann::json entry = openedSlotEntry(slot, picked);
        if (memories.size() < 4) memories.push_back(entry);
        else memories[3] = entry;
    }
    nlohmann::json& m = memories[3];
    if (m.contains("memory") && m["memory"].value("rarity", 4) > slot.maxRarity) m["memory"]["rarity"] = slot.maxRarity;
    showBaseTab();
    memoryEdited(3);
}

void HeroEditor::showBaseTab() {
    const BaseSlot slot = baseSlot();
    const bool open = slot.open && (*build_)["hero_memories"].size() > 3;
    if (open) {
        showMemory(3);
        enhancing_[3]->setWindowTitle(tr("Memory Enhancing: Special (%1)").arg(slotShown(slot.type)));
    }
    refreshInventory(3);
    refreshBoard();
}

void HeroEditor::setBuild(nlohmann::json* build) {
    const bool other = build != build_;
    build_ = build;
    if (!build_) return;
    if (other)   // another build: an open Enhancing window weighs against it from here
        for (DpsStrip* strip : enhanceDps_)
            if (strip && strip->window()->isVisible()) strip->snapshotBase();
    migrate();
    syncInventory();
    openGroup_ = -1;
    updating_ = true;
    // The hero of the build's trait tree.
    const std::string slug = (*build_)["traits"].value("tree", "");
    for (const auto& t : traitData_)
        if (t.value("slug", "") == slug) hero_->setCurrentIndex(std::max(0, hero_->findData(qs(t.value("hero", "")))));
    updating_ = false;
    refreshTrees();
    refreshPicks();
    refreshRevival(true);
    for (int i = 0; i < 3; ++i) showMemory(i);
    showBaseTab();
    applyTheme();
    refreshBoard();
    refreshScent();
    for (int i = 0; i < 4; ++i) refreshInventory(i);
    if (other) resetEnhancingUndo();   // the Enhancing windows' steps were the other build's
}

const nlohmann::json* HeroEditor::tree() const {
    if (!build_) return nullptr;
    const std::string slug = (*build_)["traits"].value("tree", "");
    for (const auto& t : traitData_)
        if (t.value("slug", "") == slug) return &t;
    return nullptr;
}

nlohmann::json& HeroEditor::memory(int i) { return (*build_)["hero_memories"][i]; }

void HeroEditor::refreshMemoryLines() {
    if (!build_) return;
    // The three slots, and the Base Trait slot's memory when a revival opens it.
    const int worn = (*build_)["hero_memories"].size() > 3 && baseSlot().open ? 4 : 3;
    for (int i = 0; i < worn; ++i) {
        if (!memory(i).contains("memory")) continue;
        nlohmann::json& mem = memory(i)["memory"];
        if (mem.contains("logged_base")) {
            // Rounded like any reduced value (ASSUMED for the boost).
            const MemoryPanel& p = panels_[i];
            const double plain = baseStatValue(p.baseStat->currentData().toString().toStdString(), p.rarity->currentIndex(),
                                               p.level->value());
            const double logged = mem["logged_base"].get<double>();
            mem.erase("logged_base");
            if (std::abs(logged - reducedValue(plain, revivalBoost(p.rarity->currentIndex()))) < 0.5 && std::abs(logged - plain) >= 0.5) {
                const bool wasUpdating = updating_;
                updating_ = true;
                p.baseBoost->setChecked(true);
                updating_ = wasUpdating;
                refreshAffixRows(i);
            }
        }
        memoryEdited(i);
    }
}

void HeroEditor::dropCopies(long long firstNew) {
    if (!build_) return;
    nlohmann::json& equipped = (*build_)["memory_equipped"];
    if (!equipped.is_object()) return;
    const auto isWorn = [&equipped](long long id) {
        return std::any_of(equipped.begin(), equipped.end(), [id](const nlohmann::json& w) { return w == id; });
    };
    for (int i = 0; i < 4; ++i) {
        const long long id = equippedId(i);
        const nlohmann::json* item = id >= firstNew ? inventoryItem(id) : nullptr;
        if (!item) continue;
        nlohmann::json what = *item;
        for (const auto& have : inventory()) {
            const long long old = have.value("id", 0LL);
            if (old <= 0 || old >= firstNew || isWorn(old)) continue;
            what["id"] = old;
            if (have != what) continue;
            equipped[slotKey(i).toStdString()] = old;
            auto& inv = inventory();
            inv.erase(std::find_if(inv.begin(), inv.end(), [id](const nlohmann::json& m) { return m.value("id", 0LL) == id; }));
            break;
        }
    }
    for (int i = 0; i < 4; ++i) refreshInventory(i);
}

double HeroEditor::baseFactor(int i) const {
    return (i == 3 ? baseSlot().factor : 1.0) *
           (panels_[i].baseBoost->isChecked() ? revivalBoost(panels_[i].rarity->currentIndex()) : 1.0);
}

// Older build files: picks from the chosen nodes (in order, after the base trait), and one memory entry
// per slot in Origin, Discipline, Progress order, kept as custom lines with their trait level. The base
// trait memory follows them, and only while a revival line opens its slot.
void HeroEditor::migrate() {
    nlohmann::json& traits = (*build_)["traits"];
    if (!traits.is_object()) traits = nlohmann::json::object();
    if (!traits.contains("picks")) {
        nlohmann::json picks = nlohmann::json::array();
        const auto& nodes = traits.value("nodes", nlohmann::json::array());
        for (std::size_t n = 1; n < nodes.size() && picks.size() < 3; ++n) picks.push_back(nodes[n].value("name", ""));
        while (picks.size() < 3) picks.push_back("");
        traits["picks"] = picks;
    }
    nlohmann::json old = build_->value("hero_memories", nlohmann::json::array());
    nlohmann::json ordered = nlohmann::json::array();
    for (int i = 0; i < 3; ++i) {
        nlohmann::json entry = {{"slot", kMemorySlots[i]}, {"name", kMemoryNames[i]}, {"lines", nlohmann::json::array()},
                                {"trait_level_bonus", 1}};
        for (const auto& m : old)
            if (m.value("slot", "") == kMemorySlots[i]) entry = m;
        ordered.push_back(entry);
    }
    (*build_)["hero_memories"] = ordered;
    if (baseSlot().open)
        for (const auto& m : old)
            if (m.value("slot", "") == kBaseSlot) {
                (*build_)["hero_memories"].push_back(m);
                break;
            }
}

void HeroEditor::refreshTrees() {
    const bool wasUpdating = updating_;
    updating_ = true;
    const std::string current = build_ ? (*build_)["traits"].value("tree", "") : "";
    tree_->clear();
    for (const auto& t : traitData_)
        if (qs(t.value("hero", "")) == hero_->currentData().toString())
            tree_->addItem(treeTitle(t.value("slug", "")), qs(t.value("slug", "")));
    tree_->setCurrentIndex(std::max(0, tree_->findData(qs(current))));
    updating_ = wasUpdating;
}

// Allowed nodes for each pick. Linked trees: a child of the base trait or of an earlier pick (owner).
// Other trees: one node from the pick's level group (45, 60, 75). When a level group holds two node
// groups (tlidb ids sharing id / 10; only Creative Genius), one node is picked from each, both at the
// same memory's trait level (owner).
void HeroEditor::refreshPicks() {
    const bool wasUpdating = updating_;
    updating_ = true;
    const nlohmann::json* t = tree();
    nlohmann::json& picks = (*build_)["traits"]["picks"];
    nlohmann::json& second = (*build_)["traits"]["picks_b"];
    if (!second.is_array()) second = nlohmann::json::array({"", "", ""});
    std::string base;
    std::map<long long, std::string> nameById;
    std::map<std::string, long long> idByName;
    if (t)
        for (const auto& n : (*t)["nodes"]) {
            nameById[n.value("id", 0LL)] = n.value("name", "");
            idByName[n.value("name", "")] = n.value("id", 0LL);
            if (n.value("required_level", 0) <= 1) base = n.value("name", "");
        }
    baseTrait_->setText(t ? qs(base) + (baseTraitOff() ? QString("  (switched off)") : QString("  (level %1)").arg(baseTraitLevel()))
                          : QString());
    const bool linked = t && !t->value("tree_links", nlohmann::json::array()).empty();
    std::set<std::string> taken = {base};
    for (int i = 0; i < 3; ++i) {
        QStringList options, optionsB;
        if (t && linked) {
            for (const auto& link : (*t)["tree_links"]) {
                const std::string parent = nameById[link.value("parent", 0LL)];
                const std::string child = nameById[link.value("child", 0LL)];
                if (taken.contains(parent) && !taken.contains(child)) options << qs(child);
            }
        } else if (t) {
            std::map<long long, QStringList> groups;   // id / 10 -> nodes
            for (const auto& name : t->value("tiers", nlohmann::json::object()).value(kPickLevels[i], nlohmann::json::array()))
                groups[idByName[name.get<std::string>()] / 10] << qs(name.get<std::string>());
            auto g = groups.begin();
            if (g != groups.end()) options = (g++)->second;
            if (g != groups.end() && groups.size() == 2) optionsB = g->second;
            else
                for (; g != groups.end(); ++g) options << g->second;
        }
        options.removeDuplicates();
        picksB_[i]->clear();
        picksB_[i]->addItem("(None)", QString());   // never shown: a hidden list
        for (const QString& o : optionsB) picksB_[i]->addItem(o, o);
        picksB_[i]->setVisible(!optionsB.isEmpty());
        const QString currentB = qs(second[i].is_string() ? second[i].get<std::string>() : "");
        const int indexB = picksB_[i]->findData(currentB);
        if (indexB < 0 && !currentB.isEmpty()) second[i] = "";
        picksB_[i]->setCurrentIndex(std::max(0, indexB));
        picks_[i]->clear();
        picks_[i]->addItem("(None)", QString());   // never shown: a hidden list
        for (const QString& o : options) picks_[i]->addItem(o, o);
        const QString current = qs(picks[i].is_string() ? picks[i].get<std::string>() : "");
        int index = picks_[i]->findData(current);
        if (index < 0 && !current.isEmpty()) picks[i] = "";   // no longer reachable
        picks_[i]->setCurrentIndex(std::max(0, index));
        if (index > 0) taken.insert(current.toStdString());
        pickLevels_[i]->setText(index > 0 ? QString("Level %1").arg(traitLevel(i)) : QString());
    }
    refreshFourthPick(taken);
    updating_ = wasUpdating;
    writeTraits();
    refreshBoard();
}

// The revived memory that opens a fourth trait (its line, whatever the tier).
bool HeroEditor::fourthTraitOpen() const {
    if (!build_ || !build_->contains("hero_memories")) return false;
    const auto& memories = (*build_)["hero_memories"];
    for (std::size_t i = 0; i < 3 && i < memories.size(); ++i)
        if (revivalText(memories[i]).contains("Max Youga Count in the Universe")) return true;
    return false;
}

// The fourth trait's choices: with all three picks made, a node reachable from the base trait or a pick (owner,
// 2026-11-10). A saved one that is no longer reachable is dropped.
void HeroEditor::refreshFourthPick(const std::set<std::string>& taken) {
    fourthOptions_.clear();
    nlohmann::json& traits = (*build_)["traits"];
    const nlohmann::json* t = tree();
    const auto& picks = traits["picks"];
    bool full = picks.is_array() && picks.size() >= 3;
    for (std::size_t i = 0; full && i < 3; ++i) full = picks[i].is_string() && !picks[i].get<std::string>().empty();
    if (t && full && fourthTraitOpen()) {
        std::map<long long, std::string> names;
        for (const auto& n : (*t)["nodes"]) names[n.value("id", 0LL)] = n.value("name", "");
        for (const auto& link : t->value("tree_links", nlohmann::json::array())) {
            const std::string parent = names[link.value("parent", 0LL)], child = names[link.value("child", 0LL)];
            if (taken.contains(parent) && !taken.contains(child)) fourthOptions_ << qs(child);
        }
        fourthOptions_.removeDuplicates();
    }
    if (traits.contains("extra_pick") && !fourthOptions_.contains(qs(traits.value("extra_pick", "")))) traits.erase("extra_pick");
}

// Trait level a memory gives its pick: +1 at memory levels 0, 30 and 50, +2 from "+2 to Hero Trait
// Level", at most 5 (owner). Custom memories keep the level written in the build file.
int HeroEditor::traitLevel(int i) { return traitLevelOf(memory(i)); }

int HeroEditor::traitLevelOf(const nlohmann::json& m) {
    if (!m.contains("memory")) return std::clamp(m.value("trait_level_bonus", 1), 1, 5);
    const int level = m["memory"].value("level", 1);
    int traitLevel = 1 + (level >= 30 ? 1 : 0) + (level >= 50 ? 1 : 0);
    for (const auto& l : m.value("lines", nlohmann::json::array()))
        if (l.get<std::string>().find("to Hero Trait Level") != std::string::npos) traitLevel += 2;
    return std::min(traitLevel, 5);
}

// The base trait is level 1, or levelled by the base trait memory when a revival opens its slot (owner).
int HeroEditor::baseTraitLevel() {
    return baseSlot().open && (*build_)["hero_memories"].size() > 3 ? traitLevel(3) : 1;
}

// "nodes" for the engine: the base trait, then each pick at its memory's trait level.
void HeroEditor::writeTraits() {
    const nlohmann::json* t = tree();
    nlohmann::json& traits = (*build_)["traits"];
    nlohmann::json nodes = nlohmann::json::array();
    if (t) {
        for (const auto& n : (*t)["nodes"])
            if (n.value("required_level", 0) <= 1) nodes.push_back({{"name", n.value("name", "")}, {"level", baseTraitLevel()}});
        const auto& picks = traits["picks"];
        const auto& second = traits.value("picks_b", nlohmann::json::array());
        for (int i = 0; i < 3 && i < static_cast<int>(second.size()); ++i)
            if (second[i].is_string() && !second[i].get<std::string>().empty())
                nodes.push_back({{"name", second[i]}, {"level", traitLevel(i)}});
        for (int i = 0; i < 3 && i < static_cast<int>(picks.size()); ++i)
            if (picks[i].is_string() && !picks[i].get<std::string>().empty())
                nodes.push_back({{"name", picks[i]}, {"level", traitLevel(i)}});
        // The revival's fourth trait: at its max, 5, tied to no memory (owner, 2026-11-10).
        if (const std::string extra = traits.value("extra_pick", ""); !extra.empty() && fourthTraitOpen())
            nodes.push_back({{"name", extra}, {"level", 5}});
    }
    traits["nodes"] = nodes;
}

void HeroEditor::showMemory(int i) {
    const bool wasUpdating = updating_;
    updating_ = true;
    MemoryPanel& p = panels_[i];
    const nlohmann::json& m = memory(i);
    const bool built = m.contains("memory");
    if (i == 3) {
        // The base trait slot takes the memory type and at most the rarity its revival line names.
        const BaseSlot slot = baseSlot();
        if (baseType_ != slot.type) {
            fillBaseStats(3);
            baseType_ = slot.type;
        }
        if (auto* model = qobject_cast<QStandardItemModel*>(p.rarity->model()))
            for (int r = 0; r < 5; ++r) model->item(r)->setEnabled(r <= slot.maxRarity);
    }
    p.kind->setCurrentIndex(built ? 0 : 1);
    p.poolPage->setVisible(built);
    p.customPage->setVisible(!built);
    QStringList lines;
    for (const auto& l : m.value("lines", nlohmann::json::array())) lines << qs(l.get<std::string>());
    p.customLines->setPlainText(lines.join('\n'));
    p.customLevel->setValue(std::clamp(m.value("trait_level_bonus", 1), 1, 5));
    if (built) {
        const auto& mem = m["memory"];
        p.rarity->setCurrentIndex(std::clamp(mem.value("rarity", 4), 0, 4));
        p.level->setRange(1, kCap[p.rarity->currentIndex()]);
        p.level->setValue(mem.value("level", 1));
        p.baseStat->setCurrentIndex(std::clamp(mem.value("base", 0), 0, std::max(0, p.baseStat->count() - 1)));
        p.baseBoost->setChecked(mem.value("base_boost", false));
        p.baseBoost->setText(revivalBoostLabel(p.rarity->currentIndex()));
        // Affix rows: restore families and tiers, then values.
        for (auto [rows, key] : {std::pair{p.fixed, "fixed"}, std::pair{p.random, "random"}}) {
            const auto& saved = mem.value(key, nlohmann::json::array());
            for (int r = 0; r < 2; ++r) {
                rows[r].family->clear();
                if (r < static_cast<int>(saved.size())) {
                    rows[r].family->addItem("Saved", qs(saved[r].value("family", "")));   // never shown: a hidden list
                    rows[r].tier->clear();
                    rows[r].tier->addItem("Saved", qs(saved[r].value("tier", "")));   // never shown: a hidden list
                }
            }
        }
        refreshAffixRows(i);
        for (auto [rows, key] : {std::pair{p.fixed, "fixed"}, std::pair{p.random, "random"}}) {
            const auto& saved = mem.value(key, nlohmann::json::array());
            for (int r = 0; r < 2 && r < static_cast<int>(saved.size()); ++r) {
                std::vector<double> values;
                for (const auto& v : saved[r].value("values", nlohmann::json::array())) values.push_back(v.get<double>());
                rows[r].roll->setText(rows[r].roll->text(), values);
            }
        }
    }
    updating_ = wasUpdating;
    p.summary->setText(summary(i));
    refreshEnhancing(i);
}

QString HeroEditor::summary(int i) {
    if (i < 3) return QString("Gives its trait level %1.").arg(traitLevel(i));
    const BaseSlot slot = baseSlot();
    return QString("Gives the base trait level %1. Base stat and random affixes at %2% (fixed affixes in full). "
                   "The base trait's Artificial Moon affixes need level 5.")
        .arg(traitLevel(i))
        .arg(formatNumber(slot.factor * 100));
}

// Fills each affix row with the families its pool allows at this rarity (tier limit) and that are not
// used by the other row, keeping the current choice; shows only as many rows as the rarity and level give.
void HeroEditor::refreshAffixRows(int i) {
    const bool wasUpdating = updating_;
    updating_ = true;
    MemoryPanel& p = panels_[i];
    const int rarity = p.rarity->currentIndex();
    const int level = p.level->value();
    p.baseValue->setText(QString("= %1").arg(
        qs(p.baseStat->currentData().toString().toStdString())
            .replace(QRegularExpression("\\d+(?:\\.\\d+)?"),
                     formatNumber(reducedValue(baseStatValue(p.baseStat->currentData().toString().toStdString(), rarity, level), baseFactor(i)))),
        0));
    for (auto [rows, kind, savedKey, count] : {std::tuple{p.fixed, "Fixed Affix", "fixed", kFixed[rarity]},
                                          std::tuple{p.random, "Random Affix", "random", randomCount(rarity, level)}}) {
        const auto& rowsData = pool(crafting_, memoryType(i), kind);
        nlohmann::json savedRows = nlohmann::json::array();
        if (build_ && (*build_)["hero_memories"].is_array() && i < static_cast<int>((*build_)["hero_memories"].size()))
            savedRows = memory(i).value("memory", nlohmann::json::object()).value(savedKey, nlohmann::json::array());
        for (int r = 0; r < 2; ++r) {
            AffixRow& row = rows[r];
            const bool active = r < count;
            row.family->setVisible(active);
            row.tier->setVisible(active);
            row.roll->setVisible(active);
            const QString currentFamily = row.family->currentData().toString();
            const QString currentTier = row.tier->currentData().toString();
            const QString otherFamily = rows[1 - r].family->currentData().toString();
            row.family->clear();
            row.family->addItem("(Empty)", QString());   // never shown: a hidden list
            std::set<QString> seen;
            for (const auto& a : rowsData) {
                const int tier = std::atoi(a.value("tier", "9").c_str());
                if (tier < kBestTier[rarity]) continue;
                const QString key = familyKey(qs(a.value("text", "")));
                if (seen.contains(key) || (key == otherFamily && key != currentFamily)) continue;
                seen.insert(key);
                row.family->addItem(patternShown(qs(a.value("text", ""))), key);
            }
            int familyIndex = row.family->findData(currentFamily);
            if (familyIndex < 0 && !currentFamily.isEmpty())
                for (const auto& a : rowsData)
                    if (sameFamily(qs(a.value("text", "")), currentFamily))
                        familyIndex = row.family->findData(familyKey(qs(a.value("text", ""))));
            row.family->setCurrentIndex(std::max(0, familyIndex));
            // Tiers of the chosen family allowed at this rarity, best first.
            row.tier->clear();
            const QString family = row.family->currentData().toString();
            std::vector<std::pair<int, QString>> tiers = poolTiers(rowsData, rarity, family);
            // Tiers tlidb leaves out: the owner's table (memory_tiers_owner.json, e.g. T0 Critical Strike Damage
            // +(60–68)%), then a tier only the game log named (an imported row's own text, e.g. a Memory Revival
            // upgrade). Each keeps its text in the saved row.
            std::map<int, QString> extra;   // tier -> label suffix
            auto addExtra = [&](int tier, const QString& text, const QString& why) {
                if (tier < kBestTier[rarity] || text.isEmpty() ||
                    std::any_of(tiers.begin(), tiers.end(), [tier](const auto& t) { return t.first == tier; }))
                    return;
                tiers.emplace_back(tier, text);
                extra[tier] = why;
            };
            // An owner row names the tlidb line it upgrades ("upgrades"): a T0 can add a line ("Immune to Slow | +6%
            // additional damage"), so its own text need not share the family's pattern.
            for (const auto& o : crafting_.value("memory_tiers_owner", nlohmann::json::object()).value(kind, nlohmann::json::array()))
                if (familyKey(qs(o.value("upgrades", o.value("text", "")))) == family)
                    addExtra(std::atoi(o.value("tier", "9").c_str()), qs(o.value("text", "")), tr(" (in game, not on tlidb)"));
            if (r < static_cast<int>(savedRows.size()) && savedRows[r].value("upgraded", false) &&
                qs(savedRows[r].value("family", "")) == family)
                addExtra(std::atoi(savedRows[r].value("tier", "9").c_str()), qs(savedRows[r].value("text", "")), tr(" (from the game log)"));
            std::sort(tiers.begin(), tiers.end());
            for (const auto& [tier, text] : tiers) {
                const auto e = extra.find(tier);
                row.tier->addItem("T" + QString::number(tier) + (e != extra.end() ? e->second : QString()), QString::number(tier));
                if (e != extra.end()) row.tier->setItemData(row.tier->count() - 1, text, Qt::UserRole + 1);
            }
            const int kept = row.tier->findData(currentTier);
            row.tier->setCurrentIndex(kept >= 0 ? kept : tiers.empty() ? 0 : newAffixTier(i, rows == &p.fixed[0], tiers));
            QString text;
            for (const auto& [tier, t] : tiers)
                if (QString::number(tier) == row.tier->currentData().toString()) text = t;
            if (!active || family.isEmpty()) text.clear();
            if (text != row.roll->text()) row.roll->setText(text);
            else row.roll->refreshPreview();   // the base trait slot's reduction may have changed
        }
    }
    updating_ = wasUpdating;
}

// The memory's modifier lines, then its revival line's. In the base trait slot the base stat and random
// affixes are reduced by the revival line's %, fixed affixes are not (owner).
QStringList HeroEditor::memoryLines(int i) const {
    const MemoryPanel& p = panels_[i];
    QStringList out;
    if (p.kind->currentIndex() == 1) {
        for (const QString& l : p.customLines->toPlainText().split('\n'))
            if (!l.trimmed().isEmpty()) out << l.trimmed();
    } else {
        const double factor = i == 3 ? baseSlot().factor : 1.0;
        const QString base = p.baseStat->currentData().toString();
        if (!base.isEmpty())
            out << QString(base).replace(
                QRegularExpression("\\d+(?:\\.\\d+)?"),
                formatNumber(reducedValue(baseStatValue(base.toStdString(), p.rarity->currentIndex(), p.level->value()), baseFactor(i))));
        const int rarity = p.rarity->currentIndex();
        // An affix of several lines ("Immune to Slow | +6% additional damage") is one engine line each.
        for (int r = 0; r < kFixed[rarity]; ++r)
            if (!p.fixed[r].roll->text().isEmpty()) out << p.fixed[r].roll->resolved().split(" | ");
        for (int r = 0; r < randomCount(rarity, p.level->value()); ++r)
            if (!p.random[r].roll->text().isEmpty())
                out << resolveScaled(p.random[r].roll->text(), p.random[r].roll->values(), factor).split(" | ");
    }
    if (i < 3 && build_) out << revivalModLines(revivalText((*build_)["hero_memories"][i]));
    return out;
}

void HeroEditor::memoryEdited(int i) {
    if (!build_) return;
    MemoryPanel& p = panels_[i];
    nlohmann::json& m = memory(i);
    nlohmann::json lines = nlohmann::json::array();
    for (const QString& l : memoryLines(i)) lines.push_back(l.toStdString());
    m["lines"] = lines;
    if (p.kind->currentIndex() == 1) {
        m.erase("memory");
        m["trait_level_bonus"] = p.customLevel->value();
    } else {
        nlohmann::json mem = {{"rarity", p.rarity->currentIndex()}, {"level", p.level->value()},
                              {"base", p.baseStat->currentIndex()}};
        if (p.baseBoost->isChecked()) mem["base_boost"] = true;
        const int rarity = p.rarity->currentIndex();
        for (auto [rows, key, count] : {std::tuple{p.fixed, "fixed", kFixed[rarity]},
                                        std::tuple{p.random, "random", randomCount(rarity, p.level->value())}}) {
            mem[key] = nlohmann::json::array();
            for (int r = 0; r < count; ++r)
                if (!rows[r].family->currentData().toString().isEmpty()) {
                    mem[key].push_back({{"family", rows[r].family->currentData().toString().toStdString()},
                                        {"tier", rows[r].tier->currentData().toString().toStdString()},
                                        {"values", rows[r].roll->values()}});
                    if (const QString text = rows[r].tier->currentData(Qt::UserRole + 1).toString(); !text.isEmpty()) {
                        mem[key].back()["text"] = text.toStdString();
                        mem[key].back()["upgraded"] = true;
                    }
                }
        }
        m["memory"] = mem;
        m["trait_level_bonus"] = traitLevel(i);
    }
    p.summary->setText(summary(i));
    refreshPicks();
    storeWorn();
    refreshEnhancing(i);
    if (inventoryDialogs_[i] && inventoryDialogs_[i]->isVisible()) refreshInventory(i);
    emit changed();
    if (enhanceDps_[i]) enhanceDps_[i]->schedule();
    if (enhanceUndo_[i] && !undoingMemory_) enhanceUndo_[i]->note();
}

// The Enhancing window's own Undo / Redo (CraftUndo, owner 2026-11-23): its steps are the slot's worn memory as it was.
// Undoing puts that back and reloads the memories as wearing one does (the Special slot follows a revival), as one more
// change to the build.
void HeroEditor::buildEnhancingUndo(int i, QVBoxLayout* column) {
    enhanceUndo_[i] = new CraftUndo(
        enhancing_[i],
        [this, i] {
            if (!build_ || i >= static_cast<int>((*build_)["hero_memories"].size())) return nlohmann::json();
            return (*build_)["hero_memories"][i];
        },
        [this, i](const nlohmann::json& entry) {
            if (!build_ || entry.is_null() || i >= static_cast<int>((*build_)["hero_memories"].size())) return;
            (*build_)["hero_memories"][i] = entry;
            undoingMemory_ = true;
            reloadMemories();
            undoingMemory_ = false;
        });
    auto* row = new QHBoxLayout;
    row->addWidget(enhanceUndo_[i]->buttons());
    row->addWidget(ModDps::ownBox());
    row->addStretch(1);
    column->addLayout(row);
}

void HeroEditor::resetEnhancingUndo(int slot) {
    for (int i = 0; i < 4; ++i)
        if (enhanceUndo_[i] && (slot < 0 || slot == i)) enhanceUndo_[i]->reset();
}

HeroEditor::~HeroEditor() { waitForDps(); }

void HeroEditor::waitForDps() { dpsAsker_->wait(); }

void HeroEditor::setDpsFunction(std::function<double(const nlohmann::json&)> dps) {
    dpsOf_ = dps;
    dpsAsker_->setDps(dps);
    for (DpsStrip* strip : enhanceDps_)
        if (strip)
            strip->setFunctions(dps, [this] { return build_ ? *build_ : nlohmann::json::object(); });
    if (!modDps_) modDps_ = new ModDps(this);
    modDps_->setFunctions(dps, [this] { return modDpsPass(); });
}

// --- The game-style page ------------------------------------------------------------------------

namespace {

// "Spacetime Witness|Youga" -> "Spacetime Witness Youga"; tlidb names Bing "Pin".
QString heroTitle(const std::string& hero) {
    QStringList parts = qs(hero).split('|');
    for (QString& part : parts) {
        const QString shown = lang::name(part.trimmed());
        part = shown == "Pin" ? QString("Bing") : shown;
    }
    return parts.join(' ');
}

// A trait tree's colour: the strongest hue of its base trait's icon, so each hero's page takes its own colours
// (Youga purple, Selena's Dance of the Deep red, Sage green), as the game's screens do.
QColor treeAccent(const QPixmap& icon) {
    if (icon.isNull()) return QColor("#b07ae8");
    const QImage img = icon.toImage().scaled(40, 40).convertToFormat(QImage::Format_ARGB32);
    double bins[36] = {};
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = QColor::fromRgba(img.pixel(x, y));
            float h, s, v;
            c.getHsvF(&h, &s, &v);
            if (c.alpha() < 128 || h < 0 || s < 0.35f || v < 0.3f) continue;
            bins[static_cast<int>(h * 36) % 36] += s * v;
        }
    int best = 0;
    double bestScore = -1;
    for (int k = 0; k < 36; ++k) {
        const double score = bins[(k + 35) % 36] + bins[k] + bins[(k + 1) % 36];
        if (score > bestScore) {
            bestScore = score;
            best = k;
        }
    }
    return bestScore <= 0 ? QColor("#b07ae8") : QColor::fromHsvF((best + 0.5f) / 36.0f, 0.62f, 0.95f);
}

// Memory colours by rarity (owner, 2026-10-31): Normal grey, Magic teal, Rare purple, Epic yellow, Ultimate red.
const char* tileRarity(int rarity) {
    switch (rarity) {
    case 0: return "base";
    case 1: return "magic";
    case 2: return "rare";
    case 3: return "epic";
    case 4: return "ultimate";
    default: return "base";
    }
}

// The memory card's header colour by rarity.
const char* rarityHeader(int rarity) {
    switch (rarity) {
    case 0: return "#4e4e4e";
    case 1: return "#1f6670";
    case 2: return "#5c3c8c";
    case 3: return "#8a6e14";
    default: return "#7a2622";
    }
}

// The memory slot's fill on the board, as the game colours the slot of an installed memory.
QColor slotFill(int rarity) {
    switch (rarity) {
    case 0: return QColor("#5a5a5a");
    case 1: return QColor("#1f7480");
    case 2: return QColor("#64409a");
    case 3: return QColor("#a68418");
    case 4: return QColor("#8e2a22");
    default: return QColor();   // custom affixes: no rarity
    }
}

QPixmap diamond(const QColor& c) {
    const qreal dpr = qApp ? qApp->devicePixelRatio() : 1.0;
    QPixmap pm(QSize(14, 14) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawPolygon(QPolygonF({QPointF(7, 1), QPointF(13, 7), QPointF(7, 13), QPointF(1, 7)}));
    return pm;
}

QLabel* cardText(const QString& text, const QString& style, double size = 1.0) {
    auto* l = new keywords::Label(text);
    l->setWordWrap(true);
    l->setStyleSheet(style + " background: transparent;");
    if (size != 1.0) {
        QFont f = l->font();
        f.setPointSizeF(f.pointSizeF() * size);
        l->setFont(f);
    }
    return l;
}

// A trait's or memory's name: no word of it is a keyword.
QLabel* cardName(const QString& text, const QString& style, double size) {
    QLabel* l = cardText(text, style, size);
    static_cast<keywords::Label*>(l)->setName();
    return l;
}

QFrame* cardRule() {
    auto* line = new QFrame;
    line->setFixedHeight(1);
    line->setStyleSheet("background: rgba(255,255,255,40);");
    return line;
}

void clearBox(QLayout* layout) {
    while (QLayoutItem* item = layout->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        if (QLayout* l = item->layout()) clearBox(l);
        delete item;
    }
}

bool emptyMemory(const nlohmann::json& entry) {
    return !entry.contains("memory") && !entry.contains("revival") && entry.value("lines", nlohmann::json::array()).empty() &&
           entry.value("trait_level_bonus", 1) <= 1;
}

const nlohmann::json* nodeNamed(const nlohmann::json& tree, const std::string& name) {
    for (const auto& n : tree["nodes"])
        if (n.value("name", "") == name) return &n;
    return nullptr;
}

// Scent Bottles (Sage): the Active Skill slot each takes and one entry per Ingredient slot the build's traits give,
// listing the Ingredients of the trait that gives it. "Any Scent Bottle" slots go to every bottle the build has.
// A trait whose Ingredients come in as many kinds as the slots it gives fills one slot per kind (owner, 2026-10-31:
// three options a slot; Licorice Note's two slots are its Damage and its Defense Ingredients).
struct Bottle {
    QString kind;   // "basic", "special"
    int slot = 0;   // 1-based Active Skill slot
    std::vector<QStringList> pickers;
    QStringList pickerKinds;   // "Damage Ingredient", one per picker
};

std::vector<Bottle> scentBottles(const nlohmann::json& build, const nlohmann::json& traitData) {
    std::vector<Bottle> out;
    const nlohmann::json traits = build.value("traits", nlohmann::json::object());
    static const std::regex kSlot(R"(the (second|third) active skill slot is treated as the (basic|special) scent bottle)", std::regex::icase);
    static const std::regex kCount(R"(elixir skills from (basic|special|any) scent bottle can be equipped with (\d+) (?:additional )?ingredients?)",
                                   std::regex::icase);
    struct Count {
        std::string bottle;   // "basic", "special", "any"
        QString kind;         // the Ingredients' kind, or empty for several
        QStringList names;
    };
    std::vector<Count> counts;   // one per Ingredient slot
    for (const auto& tree : traitData) {
        if (!tree.is_object() || tree.value("slug", "") != traits.value("tree", "")) continue;
        for (const auto& want : traits.value("nodes", nlohmann::json::array())) {
            const nlohmann::json* node = nodeNamed(tree, want.value("name", ""));
            if (!node) continue;
            for (const auto& lv : node->value("levels", nlohmann::json::array())) {
                if (lv.value("level", 0) != want.value("level", 1)) continue;
                QStringList names, kinds;
                std::map<QString, QStringList> byKind;
                for (const auto& ing : lv.value("ingredients", nlohmann::json::array())) {
                    names << qs(ing.value("name", ""));
                    const QString kind = qs(ing.value("kind", ""));
                    if (!kinds.contains(kind)) kinds << kind;
                    byKind[kind] << qs(ing.value("name", ""));
                }
                for (const auto& a : lv.value("affix", nlohmann::json::array())) {
                    const std::string text = a.is_string() ? a.get<std::string>() : std::string();
                    std::smatch m;
                    if (std::regex_search(text, m, kSlot)) {
                        std::string kind = m[2].str();
                        std::transform(kind.begin(), kind.end(), kind.begin(), ::tolower);
                        out.push_back({qs(kind), m[1].str() == "second" ? 2 : 3, {}});
                    }
                    if (std::regex_search(text, m, kCount)) {
                        std::string kind = m[1].str();
                        std::transform(kind.begin(), kind.end(), kind.begin(), ::tolower);
                        const int n = std::stoi(m[2].str());
                        for (int k = 0; k < n; ++k)
                            if (kinds.size() == n) counts.push_back({kind, kinds[k], byKind[kinds[k]]});
                            else counts.push_back({kind, kinds.size() == 1 ? kinds[0] : QString(), names});
                    }
                }
            }
        }
    }
    for (Bottle& b : out)
        for (const Count& c : counts)
            if (c.bottle == "any" || qs(c.bottle) == b.kind) {
                b.pickers.push_back(c.names);
                b.pickerKinds << c.kind;
            }
    return out;
}

} // namespace

QString HeroEditor::slotKey(int slot) const { return slot < 3 ? QString(kMemorySlots[slot]) : QString(kBaseSlot); }

nlohmann::json& HeroEditor::inventory() {
    nlohmann::json& inv = (*build_)["memory_inventory"];
    if (!inv.is_array()) inv = nlohmann::json::array();
    return inv;
}

nlohmann::json* HeroEditor::inventoryItem(long long id) {
    for (auto& item : inventory())
        if (item.value("id", 0LL) == id) return &item;
    return nullptr;
}

long long HeroEditor::equippedId(int slot) const {
    if (!build_ || !build_->contains("memory_equipped") || !(*build_)["memory_equipped"].is_object()) return 0;
    return (*build_)["memory_equipped"].value(slotKey(slot).toStdString(), 0LL);
}

void HeroEditor::syncInventory() { storeWorn(); }

// Every worn memory has its inventory entry, kept the same as the worn one (the panels and imports edit the worn
// copy). A slot with no memory wears nothing.
void HeroEditor::storeWorn() {
    if (!build_) return;
    nlohmann::json& equipped = (*build_)["memory_equipped"];
    if (!equipped.is_object()) equipped = nlohmann::json::object();
    nlohmann::json& inv = inventory();
    const nlohmann::json& memories = (*build_)["hero_memories"];
    long long next = tob::nextItemId(*build_, "memory_inventory");
    for (int i = 0; i < 4; ++i) {
        const std::string key = slotKey(i).toStdString();
        if (i >= static_cast<int>(memories.size()) || emptyMemory(memories[i])) {
            equipped.erase(key);
            continue;
        }
        long long id = equipped.value(key, 0LL);
        nlohmann::json* item = id ? inventoryItem(id) : nullptr;
        if (!item) {
            id = next++;
            inv.push_back(nlohmann::json::object());
            item = &inv.back();
            equipped[key] = id;
        }
        nlohmann::json copy = memories[i];
        copy.erase("slot");
        copy["id"] = id;
        *item = copy;
    }
}

void HeroEditor::reloadMemories() {
    refreshRevival(true);
    for (int i = 0; i < 3; ++i) {
        showMemory(i);
        memoryEdited(i);
    }
    syncBaseSlot();
    storeWorn();
    for (int i = 0; i < 4; ++i) refreshInventory(i);
    refreshBoard();
    emit changed();
}

bool HeroEditor::wearMemory(int slot, long long id) {
    if (!build_ || slot < 0 || slot >= static_cast<int>((*build_)["hero_memories"].size())) return false;
    nlohmann::json& memories = (*build_)["hero_memories"];
    nlohmann::json& equipped = (*build_)["memory_equipped"];
    if (!equipped.is_object()) equipped = nlohmann::json::object();
    auto emptyEntry = [&](int s) {
        return nlohmann::json{{"slot", slotKey(s).toStdString()}, {"name", kMemoryNames[memoryType(s)]},
                              {"lines", nlohmann::json::array()}, {"trait_level_bonus", 1}};
    };
    if (id == 0) {
        memories[slot] = emptyEntry(slot);
        equipped.erase(slotKey(slot).toStdString());
        reloadMemories();
        return true;
    }
    const nlohmann::json* item = inventoryItem(id);
    if (!item || item->value("name", "") != kMemoryNames[memoryType(slot)]) return false;
    if (slot == 3 && (item->contains("revival") ||
                      (item->contains("memory") && (*item)["memory"].value("rarity", 4) > baseSlot().maxRarity)))
        return false;
    // One revived memory in the build (owner).
    if (item->contains("revival"))
        for (int s = 0; s < 3; ++s)
            if (s != slot && memories[s].contains("revival") && equippedId(s) != id) return false;
    for (int s = 0; s < static_cast<int>(memories.size()); ++s)
        if (s != slot && equippedId(s) == id) {
            memories[s] = emptyEntry(s);
            equipped.erase(slotKey(s).toStdString());
        }
    nlohmann::json entry = *item;
    entry.erase("id");
    entry["slot"] = slotKey(slot).toStdString();
    memories[slot] = entry;
    equipped[slotKey(slot).toStdString()] = id;
    reloadMemories();
    return true;
}

long long HeroEditor::newMemory(int slot) {
    if (!build_) return 0;
    const int rarity = slot == 3 ? baseSlot().maxRarity : 4;
    long long id = tob::nextItemId(*build_, "memory_inventory");
    inventory().push_back({{"id", id}, {"name", kMemoryNames[memoryType(slot)]}, {"lines", nlohmann::json::array()},
                           {"trait_level_bonus", 1},
                           {"memory", {{"rarity", rarity}, {"level", kCap[rarity]}, {"base", 0},
                                       {"fixed", nlohmann::json::array()}, {"random", nlohmann::json::array()}}}});
    if (!wearMemory(slot, id)) {
        refreshInventory(slot);
        emit changed();
    }
    return id;
}

int HeroEditor::addToInventory(const std::vector<nlohmann::json>& entries) {
    if (!build_ || entries.empty()) return 0;
    long long id = tob::nextItemId(*build_, "memory_inventory");
    for (nlohmann::json entry : entries) {
        entry["id"] = id++;
        inventory().push_back(std::move(entry));
    }
    for (int s = 0; s < 4; ++s)
        if (inventoryDialogs_[s] && inventoryDialogs_[s]->isVisible()) refreshInventory(s);
    emit changed();
    return static_cast<int>(entries.size());
}

void HeroEditor::fillTile(ItemTile* tile, long long id, const nlohmann::json& entry) const {
    const std::string type = entry.value("name", "");
    const int rarity = entry.contains("memory") ? entry["memory"].value("rarity", 4) : -1;
    tile->setItem(id, tileRarity(rarity), memoryImage(type), lang::name(qs(type)));
}

void HeroEditor::showCardFor(const nlohmann::json& entry, const QStringList& checks, const QRect& anchor) {
    clearCard();
    int type = 0;
    for (int t = 0; t < 3; ++t)
        if (entry.value("name", "") == kMemoryNames[t]) type = t;
    fillMemoryCard(viewOf(entry, type), type);
    for (const QString& c : checks) {
        auto* label = cardText(checkcolour::span(tr("Check: ") + c.toHtmlEscaped()), "", 1.0);
        label->setTextFormat(Qt::RichText);
        card_->layout()->addWidget(label);
    }
    anchor_ = anchor;
    showCardAt(anchor);
}

void HeroEditor::hideCard() { card_->hide(); }

int HeroEditor::inventoryTilesForTest(int slot) const {
    return inventoryGrids_[slot] ? static_cast<int>(inventoryGrids_[slot]->tiles().size()) : -1;
}

void HeroEditor::deleteMemory(long long id) {
    if (!build_) return;
    for (int s = 0; s < static_cast<int>((*build_)["hero_memories"].size()); ++s)
        if (equippedId(s) == id) wearMemory(s, 0);
    nlohmann::json& inv = inventory();
    for (std::size_t k = 0; k < inv.size(); ++k)
        if (inv[k].value("id", 0LL) == id) {
            inv.erase(k);
            break;
        }
    resetEnhancingUndo();
    for (int i = 0; i < 4; ++i) {
        if (inventorySelected_[i] == id) inventorySelected_[i] = 0;
        refreshInventory(i);
    }
    emit changed();
}

QStringList HeroEditor::memoryInventoryLabels() const {
    QStringList out;
    if (!build_ || !build_->contains("memory_inventory")) return out;
    std::map<std::string, int> seen;
    for (const auto& item : (*build_)["memory_inventory"]) {
        const std::string name = item.value("name", "");
        QString label = QString("%1 #%2").arg(qs(name)).arg(++seen[name]);
        for (int s = 0; s < 4; ++s)
            if (equippedId(s) == item.value("id", 0LL)) label += QString(" (worn: %1)").arg(s < 3 ? kMemorySlots[s] : "Special");
        out << label;
    }
    return out;
}

// The slot's memories as the game's inventory beside the slot: "E" on the worn one; double-click wears one.
QDialog* HeroEditor::memoryInventoryDialog(int slot) {
    if (!inventoryDialogs_[slot]) {
        auto* d = new QDialog(this);
        inventoryDialogs_[slot] = d;
        d->setWindowTitle(tr("%1 memories").arg(slotShown(slot)));
        auto* v = new QVBoxLayout(d);
        inventoryInfo_[slot] = new QLabel;
        inventoryInfo_[slot]->setWordWrap(true);
        v->addWidget(inventoryInfo_[slot]);
        inventoryGrids_[slot] = new TileGrid;
        auto* scroll = new QScrollArea;
        scroll->setWidget(inventoryGrids_[slot]);
        scroll->setWidgetResizable(true);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        v->addWidget(scroll, 1);
        auto* buttons = new QHBoxLayout;
        auto* wear = new QPushButton(tr("Wear"));
        wear->setObjectName("wear");
        auto* enhance = new QPushButton(tr("Enhance..."));
        enhance->setObjectName("enhance");
        auto* add = new QPushButton(tr("New memory"));
        stylePrimaryButton(add);
        auto* remove = new QPushButton(tr("Delete"));
        remove->setObjectName("delete");
        auto* fromGame = new QPushButton(tr("Import from game..."));
        fromGame->setToolTip(tr("Memories you price-checked in game while the app is open"));
        connect(fromGame, &QPushButton::clicked, this, &HeroEditor::importFromGame);
        auto* close = new QPushButton(tr("Close"));
        buttons->addWidget(fromGame);
        buttons->addWidget(add);
        buttons->addWidget(wear);
        buttons->addWidget(enhance);
        buttons->addWidget(remove);
        buttons->addStretch();
        buttons->addWidget(close);
        v->addLayout(buttons);
        connect(close, &QPushButton::clicked, d, &QDialog::close);
        connect(add, &QPushButton::clicked, this, [this, slot] {
            inventorySelected_[slot] = newMemory(slot);
            refreshInventory(slot);
        });
        connect(wear, &QPushButton::clicked, this, [this, slot] {
            const long long id = inventorySelected_[slot];
            if (!id) return;
            if (equippedId(slot) == id) wearMemory(slot, 0);
            else if (!wearMemory(slot, id))
                inventoryInfo_[slot]->setText(tr("That memory does not fit here: only one memory can carry a revival, and the "
                                              "Special slot takes no revived memory nor one above its rarity."));
            resetEnhancingUndo(slot);   // another memory in the slot: the Enhancing window's steps were the last one's
            refreshInventory(slot);
        });
        connect(enhance, &QPushButton::clicked, this, [this, slot] {
            if (inventorySelected_[slot] && equippedId(slot) != inventorySelected_[slot]) {
                wearMemory(slot, inventorySelected_[slot]);
                resetEnhancingUndo(slot);
            }
            if (equippedId(slot)) {
                QDialog* e = enhancingDialog(slot);
                e->show();
                e->raise();
            }
        });
        connect(remove, &QPushButton::clicked, this, [this, slot] {
            if (inventorySelected_[slot]) deleteMemory(inventorySelected_[slot]);
        });
        d->resize(620, 440);
    }
    refreshInventory(slot);
    return inventoryDialogs_[slot];
}

void HeroEditor::refreshInventory(int slot) {
    QDialog* d = inventoryDialogs_[slot];
    if (!d || !build_) return;
    const std::string type = kMemoryNames[memoryType(slot)];
    const long long worn = equippedId(slot);
    if (!inventorySelected_[slot]) inventorySelected_[slot] = worn;
    std::vector<ItemTile*> tiles;
    int count = 0;
    for (const auto& item : inventory()) {
        if (item.value("name", "") != type) continue;
        ++count;
        const long long id = item.value("id", 0LL);
        const int rarity = item.contains("memory") ? item["memory"].value("rarity", 4) : -1;
        auto* tile = new ItemTile;
        tile->setItem(id, tileRarity(rarity), memoryImage(type), lang::name(qs(type)));
        tile->setCorner(id == worn ? "E" : "");
        tile->setSelected(id == inventorySelected_[slot]);
        tile->setDraggable(false);
        connect(tile, &ItemTile::clicked, this, [this, slot, id] {
            inventorySelected_[slot] = id;
            refreshInventory(slot);
        });
        connect(tile, &ItemTile::doubleClicked, this, [this, slot, id] {
            inventorySelected_[slot] = id;
            if (equippedId(slot) != id) wearMemory(slot, id);
            refreshInventory(slot);
        });
        connect(tile, &ItemTile::hovered, this, [this, slot, id, tile] {
            const nlohmann::json* item = inventoryItem(id);
            if (!item) return;
            clearCard();
            anchor_ = QRect(tile->mapToGlobal(QPoint(0, 0)), tile->size());
            fillMemoryCard(viewOf(*item, slot), slot);
            showCardAt(anchor_);
        });
        connect(tile, &ItemTile::left, card_, &QWidget::hide);
        tiles.push_back(tile);
    }
    inventoryGrids_[slot]->setTiles(tiles);
    QString info = tr("%1 (%2). Click one to select it, double-click to wear it. Enhance edits the worn memory.")
                       .arg(lang::name(qs(type)))
                       .arg(count);
    if (slot == 3) {
        const BaseSlot base = baseSlot();
        info += tr(" The Special slot takes a %1 or lower memory, with its base stat and random affixes at %2%.")
                    .arg(rarityShown(base.maxRarity))
                    .arg(formatNumber(base.factor * 100));
    }
    inventoryInfo_[slot]->setText(info);
    const bool selectedWorn = inventorySelected_[slot] && inventorySelected_[slot] == worn;
    if (auto* wear = d->findChild<QPushButton*>("wear")) {
        wear->setText(selectedWorn ? tr("Take off") : tr("Wear"));
        wear->setEnabled(inventorySelected_[slot] != 0);
    }
    if (auto* enhance = d->findChild<QPushButton*>("enhance")) enhance->setEnabled(inventorySelected_[slot] != 0);
    if (auto* remove = d->findChild<QPushButton*>("delete")) remove->setEnabled(inventorySelected_[slot] != 0);
}

// One memory slot open at a time (owner, 2026-11-11): opening a slot closes the other slots' inventories and their
// Enhancing windows.
void HeroEditor::closeOtherMemorySlots(int slot) {
    for (int i = 0; i < 4; ++i) {
        if (i == slot) continue;
        if (enhancing_[i]) enhancing_[i]->close();
        if (inventoryDialogs_[i]) inventoryDialogs_[i]->close();
    }
}

QDialog* HeroEditor::enhancingDialog(int slot) {
    refreshEnhancing(slot);
    if (enhancing_[slot] && !enhancing_[slot]->isVisible()) resetEnhancingUndo(slot);   // a history per opening
    return enhancing_[slot];
}

// An affix's text from its saved row: the pool's line of that family and tier, the owner's table, or the text the
// row saved (a tier only the game log named).
static QString affixText(const nlohmann::json& crafting, int type, const char* kind, const nlohmann::json& row) {
    if (row.value("upgraded", false) && row.contains("text")) return qs(row.value("text", ""));
    const QString family = qs(row.value("family", ""));
    const std::string tier = row.value("tier", "");
    for (const auto& a : pool(crafting, type, kind))
        if (a.value("tier", "") == tier && sameFamily(qs(a.value("text", "")), family))
            return qs(a.value("text", ""));
    for (const auto& o : crafting.value("memory_tiers_owner", nlohmann::json::object()).value(kind, nlohmann::json::array()))
        if (o.value("tier", "") == tier && familyKey(qs(o.value("upgrades", o.value("text", "")))) == family)
            return qs(o.value("text", ""));
    return qs(row.value("text", ""));
}

HeroEditor::MemoryView HeroEditor::viewOf(const nlohmann::json& entry, int slot) const {
    return viewOf(crafting_, entry, slot == 3 ? baseSlot().factor : 1.0);
}

// `factor`: what is left of its base stat and random affixes in its slot.
HeroEditor::MemoryView HeroEditor::viewOf(const nlohmann::json& crafting, const nlohmann::json& entry, double factor) {
    MemoryView v;
    v.name = qs(entry.value("name", ""));
    int type = 0;
    for (int t = 0; t < 3; ++t)
        if (v.name == kMemoryNames[t]) type = t;
    QStringList lines;
    for (const auto& l : entry.value("lines", nlohmann::json::array())) lines << qs(l.get<std::string>());
    if (!entry.contains("memory")) {
        v.custom = lines;
        v.traitLevel = std::clamp(entry.value("trait_level_bonus", 1), 1, 5);
    } else {
        const auto& m = entry["memory"];
        v.rarity = std::clamp(m.value("rarity", 4), 0, 4);
        v.level = std::clamp(m.value("level", 1), 1, kCap[v.rarity]);
        const auto& bases = pool(crafting, type, "Base Stats");
        const int base = m.value("base", 0);
        if (base >= 0 && base < static_cast<int>(bases.size())) {
            const QString text = qs(bases[base].value("text", ""));
            const double boost = m.value("base_boost", false) ? revivalBoost(v.rarity) : 1.0;
            v.base = QString(text).replace(QRegularExpression("\\d+(?:\\.\\d+)?"),
                                           formatNumber(reducedValue(baseStatValue(text.toStdString(), v.rarity, v.level), boost * factor)));
            const int change = static_cast<int>(std::lround(boost * factor * 100 - 100));
            if (change != 0) v.baseNote = QString("(%1%2%)").arg(change > 0 ? "+" : "").arg(change);
        }
        for (const auto& row : m.value("fixed", nlohmann::json::array()))
            v.fixed.emplace_back(std::atoi(row.value("tier", "9").c_str()),
                                 resolveScaled(affixText(crafting, type, "Fixed Affix", row), valuesOf(row), 1.0));
        for (const auto& row : m.value("random", nlohmann::json::array()))
            v.random.emplace_back(std::atoi(row.value("tier", "9").c_str()),
                                  resolveScaled(affixText(crafting, type, "Random Affix", row), valuesOf(row), factor));
        if (factor < 1.0) v.randomNote = QString("(-%1%)").arg(formatNumber(100 - factor * 100));
        v.traitLevel = 1 + (v.level >= 30 ? 1 : 0) + (v.level >= 50 ? 1 : 0);
        for (const QString& l : lines)
            if (l.contains("to Hero Trait Level")) v.traitLevel += 2;
        v.traitLevel = std::min(v.traitLevel, 5);
    }
    if (entry.contains("revival")) {
        const QString text = revivalText(entry);
        v.revival = revivalModLines(text);
        static const QRegularExpression tag(QStringLiteral("^\\[([^\\]]*)\\]"));
        v.revivalName = tag.match(text).captured(1);
    }
    return v;
}

// A memory entry's modifier lines in a slot, as memoryLines gives them for the panel's.
QStringList HeroEditor::entryLines(const nlohmann::json& entry, int slot) const {
    const MemoryView v = viewOf(entry, slot);
    QStringList out = v.custom;
    if (entry.contains("memory")) {
        if (!v.base.isEmpty()) out << v.base;
        for (const auto* rows : {&v.fixed, &v.random})
            for (const auto& [tier, text] : *rows) out << text.split(" | ");
    }
    if (slot < 3 && entry.contains("memory")) out << v.revival;
    return out;
}

namespace {

std::vector<std::string> plainLines(const QStringList& texts) {
    std::vector<std::string> out;
    for (const QString& text : texts)
        for (const QString& l : text.split(" | ")) out.push_back(l.toStdString());
    return out;
}

int typeOfMemory(const nlohmann::json& entry) {
    for (int t = 0; t < 3; ++t)
        if (entry.value("name", "") == kMemoryNames[t]) return t;
    return 0;
}

}  // namespace

bool HeroEditor::toSeason(const nlohmann::json& was, const nlohmann::json& now, nlohmann::json& entry, const nlohmann::json& before,
                          int slot, double factorWas, double factorNow) {
    if (!before.contains("memory") || !before["memory"].is_object()) return false;
    const auto lines = [slot](const nlohmann::json& crafting, const nlohmann::json& m, double factor) {
        const nlohmann::json own = baseStatTable();
        setBaseStatTable(crafting.value("memory_base_stats", nlohmann::json::object()));
        const MemoryView v = viewOf(crafting, m, slot == 3 ? factor : 1.0);
        setBaseStatTable(own);
        QStringList texts;
        if (!v.base.isEmpty()) texts << v.base;
        for (const auto* rows : {&v.fixed, &v.random})
            for (const auto& [tier, text] : *rows) texts << text;
        if (slot < 3) texts << v.revival;
        return nlohmann::json(plainLines(texts));
    };
    if (lines(was, before, factorWas) != before.value("lines", nlohmann::json::array())) return false;
    nlohmann::json next = entry;
    nlohmann::json& m = next["memory"];
    const int type = typeOfMemory(before);
    const auto &oldBases = pool(was, type, "Base Stats"), &newBases = pool(now, type, "Base Stats");
    if (const int base = m.value("base", 0); base >= 0 && base < static_cast<int>(oldBases.size())) {
        const auto text = itemseason::TextMap(oldBases, newBases).find(oldBases[static_cast<std::size_t>(base)].value("text", ""));
        int at = -1;
        for (int i = 0; text && i < static_cast<int>(newBases.size()); ++i)
            if (newBases[static_cast<std::size_t>(i)].value("text", "") == *text) at = i;
        if (at < 0) return false;
        m["base"] = at;
    }
    for (const auto& [key, kind] : {std::pair{"fixed", "Fixed Affix"}, std::pair{"random", "Random Affix"}})
        if (m.contains(key))
            for (auto& row : m[key]) {
                const QString old = affixText(was, type, kind, row), text = affixText(now, type, kind, row);
                if (text.isEmpty() && !old.isEmpty()) return false;
                if (row.contains("values") && !text.isEmpty()) row["values"] = itemseason::movedRolls(old, RollEditor::inRange(old, valuesOf(row)), text);
            }
    if (next.contains("revival")) {
        const std::string old = next["revival"].value("text", "");
        const auto text = itemseason::TextMap(was["memory_revival"], now["memory_revival"]).find(old);
        if (!text) return false;
        next["revival"]["values"] = itemseason::movedRolls(qs(old), RollEditor::inRange(qs(old), valuesOf(next["revival"])), qs(*text));
        next["revival"]["text"] = *text;
    }
    next["lines"] = lines(now, next, factorNow);
    entry = std::move(next);
    return true;
}

std::vector<HeroEditor::MemoryPart> HeroEditor::memoryParts(const nlohmann::json& crafting, const nlohmann::json& build, int slot) {
    const nlohmann::json& entry = build["hero_memories"][static_cast<std::size_t>(slot)];
    if (!entry.contains("memory")) return {};
    const MemoryView v = viewOf(crafting, entry, slot == 3 ? baseSlotIn(build).factor : 1.0);
    std::vector<MemoryPart> out;
    if (!v.base.isEmpty()) out.push_back({"base", 0, plainLines({v.base})});
    for (const auto& [section, rows] : {std::pair{"fixed", &v.fixed}, std::pair{"random", &v.random}})
        for (int r = 0; r < static_cast<int>(rows->size()); ++r) out.push_back({section, r, plainLines({(*rows)[static_cast<std::size_t>(r)].second})});
    if (slot < 3 && !v.revival.isEmpty()) out.push_back({"revival", 0, plainLines(v.revival)});
    nlohmann::json lines = nlohmann::json::array();
    for (const MemoryPart& p : out)
        for (const std::string& l : p.lines) lines.push_back(l);
    return lines == entry.value("lines", nlohmann::json::array()) ? out : std::vector<MemoryPart>{};
}

std::vector<HeroEditor::MemoryOption> HeroEditor::memoryOptions(const nlohmann::json& crafting, const nlohmann::json& build, int slot) {
    std::vector<MemoryOption> out;
    const nlohmann::json& entry = build["hero_memories"][static_cast<std::size_t>(slot)];
    if (!entry.contains("memory")) return out;
    const nlohmann::json& m = entry["memory"];
    const int type = typeOfMemory(entry), rarity = std::clamp(m.value("rarity", 4), 0, 4);
    const int level = std::clamp(m.value("level", 1), 1, kCap[rarity]);
    const double factor = slot == 3 ? baseSlotIn(build).factor : 1.0;
    const auto& bases = pool(crafting, type, "Base Stats");
    for (int b = 0; b < static_cast<int>(bases.size()); ++b) {
        if (b == m.value("base", 0)) continue;
        nlohmann::json other = entry;
        other["memory"]["base"] = b;
        out.push_back({{"base", 0, plainLines({viewOf(crafting, other, factor).base})}, b, {}});
    }
    for (auto [key, kind, count, scale] : {std::tuple{"fixed", "Fixed Affix", kFixed[rarity], 1.0},
                                           std::tuple{"random", "Random Affix", randomCount(rarity, level), factor}}) {
        const nlohmann::json now = m.value(key, nlohmann::json::array());
        const auto& rows = pool(crafting, type, kind);
        std::map<QString, std::pair<int, QString>> best;   // the best tier this rarity rolls of each affix
        for (const auto& a : rows) {
            const QString text = qs(a.value("text", ""));
            const int tier = std::atoi(a.value("tier", "9").c_str());
            if (tier < kBestTier[rarity]) continue;
            const auto [it, added] = best.try_emplace(familyKey(text), tier, text);
            if (!added && tier < it->second.first) it->second = {tier, text};
        }
        std::vector<QString> have;
        for (const auto& row : now) have.push_back(familyKey(affixText(crafting, type, kind, row)));
        for (int r = 0; r < count && r <= static_cast<int>(now.size()); ++r)
            for (const auto& [family, tiered] : best) {
                const auto& [tier, text] = tiered;
                const auto at = std::ranges::find(have, family);
                if (at != have.end() && (at - have.begin() != r || tier >= std::atoi(now[static_cast<std::size_t>(r)].value("tier", "9").c_str()))) continue;
                const std::vector<double> values = RollEditor::newRolls(text);
                out.push_back({{key, r, plainLines({resolveScaled(text, values, scale)})},
                               {{"family", family.toStdString()}, {"tier", std::to_string(tier)}, {"values", values}},
                               "T" + QString::number(tier)});
            }
    }
    return out;
}

void HeroEditor::levelTraits(nlohmann::json& build, const nlohmann::json& traitData, int slot) {
    nlohmann::json& entry = build["hero_memories"][static_cast<std::size_t>(slot)];
    const int level = traitLevelOf(entry);
    entry["trait_level_bonus"] = level;
    if (!build.contains("traits") || !build["traits"].contains("nodes")) return;
    nlohmann::json& traits = build["traits"];
    std::set<std::string> names;
    if (slot < 3) {
        for (const char* key : {"picks", "picks_b"})
            if (const auto picks = traits.find(key); picks != traits.end() && picks->is_array() && slot < static_cast<int>(picks->size()) && (*picks)[static_cast<std::size_t>(slot)].is_string())
                names.insert((*picks)[static_cast<std::size_t>(slot)].get<std::string>());
    } else {
        for (const auto& t : traitData)
            if (t.value("slug", "") == traits.value("tree", ""))
                for (const auto& n : t["nodes"])
                    if (n.value("required_level", 0) <= 1) names.insert(n.value("name", ""));
    }
    for (auto& n : traits["nodes"])
        if (names.contains(n.value("name", ""))) n["level"] = level;
}

// The build with `entry` worn in the slot, what follows from it included: the Special slot its revival opens or closes
// (as picking one does), the trait levels and the revival's fourth trait.
nlohmann::json HeroEditor::withMemory(int slot, const nlohmann::json& entry) {
    nlohmann::json copy = *build_;
    nlohmann::json* const own = build_;
    build_ = &copy;
    nlohmann::json& memories = copy["hero_memories"];
    const auto write = [&](int i) {
        nlohmann::json lines = nlohmann::json::array();
        for (const QString& l : entryLines(memories[i], i)) lines.push_back(l.toStdString());
        memories[i]["lines"] = lines;
        memories[i]["trait_level_bonus"] = traitLevel(i);
    };
    memories[slot] = entry;
    write(slot);
    if (const BaseSlot base = baseSlot(); !base.open) {
        while (memories.size() > 3) memories.erase(memories.size() - 1);
    } else {
        if (memories.size() < 4 || memories[3].value("name", "") != kMemoryNames[base.type]) {
            const nlohmann::json opened = openedSlotEntry(base, true);
            if (memories.size() < 4) memories.push_back(opened);
            else memories[3] = opened;
        }
        if (memories[3].contains("memory")) {
            if (memories[3]["memory"].value("rarity", 4) > base.maxRarity) memories[3]["memory"]["rarity"] = base.maxRarity;
            write(3);
        }
    }
    if (!fourthTraitOpen()) copy["traits"].erase("extra_pick");
    writeTraits();
    build_ = own;
    return copy;
}

// The tier a newly picked affix starts at, by its place in `tiers` (best first). A fixed affix's T0 comes from Memory Revival, so
// any other memory starts at the next one (owner, 2026-12-30); T0 can still be picked by hand.
int HeroEditor::newAffixTier(int i, bool fixed, const std::vector<std::pair<int, QString>>& tiers) const {
    const bool revived = build_ && (*build_)["hero_memories"].is_array() && i < static_cast<int>((*build_)["hero_memories"].size()) &&
                         (*build_)["hero_memories"][i].contains("revival");
    return fixed && !revived && tiers.size() > 1 && tiers.front().first == 0 ? 1 : 0;
}

// The saved row of an affix put in the slot's panel (its tier `tier` when this rarity rolls it, else newAffixTier), at the
// default roll: as reconstruct() would.
nlohmann::json HeroEditor::affixEntry(int i, bool fixed, const QString& family, const QString& tier) const {
    const int rarity = panels_[i].rarity->currentIndex();
    const char* kind = fixed ? "Fixed Affix" : "Random Affix";
    auto tiers = poolTiers(pool(crafting_, memoryType(i), kind), rarity, family);
    std::map<int, QString> owner;   // tiers only the owner's table has: the row keeps its text
    for (const auto& o : crafting_.value("memory_tiers_owner", nlohmann::json::object()).value(kind, nlohmann::json::array())) {
        const int t = std::atoi(o.value("tier", "9").c_str());
        if (t < kBestTier[rarity] || familyKey(qs(o.value("upgrades", o.value("text", "")))) != family) continue;
        if (std::any_of(tiers.begin(), tiers.end(), [t](const auto& x) { return x.first == t; })) continue;
        tiers.emplace_back(t, qs(o.value("text", "")));
        owner[t] = tiers.back().second;
    }
    if (tiers.empty()) return nullptr;
    std::sort(tiers.begin(), tiers.end());
    auto at = std::find_if(tiers.begin(), tiers.end(), [&](const auto& x) { return QString::number(x.first) == tier; });
    if (at == tiers.end()) at = tiers.begin() + newAffixTier(i, fixed, tiers);
    nlohmann::json row = {{"family", family.toStdString()}, {"tier", std::to_string(at->first)}, {"values", RollEditor::defaults(at->second)}};
    if (const auto o = owner.find(at->first); o != owner.end()) {
        row["text"] = o->second.toStdString();
        row["upgraded"] = true;
    }
    return row;
}

void HeroEditor::clearCard() {
    cardTrait_.clear();
    clearBox(card_->layout());
}

// The build, then the build as if it did not have this trait (owner, 2026-12-09): what needs it goes with it. The base
// trait: switched off (every pick and the tree's effects go too). A pick: in a linked tree, the picks no longer reached
// from the base trait; a pick of the three, the revival's fourth trait (it needs all three). A trait not picked: the
// build with it (withTrait). Nothing while the base trait is switched off (no trait counts then).
DpsAsk HeroEditor::traitAsk(const QString& name) {
    DpsAsk ask;
    const nlohmann::json* t = tree();
    const nlohmann::json* node = t ? nodeNamed(*t, name.toStdString()) : nullptr;
    if (!dpsOf_ || !build_ || !node || baseTraitOff()) return ask;
    nlohmann::json without = *build_;
    nlohmann::json& traits = without["traits"];
    if (node->value("required_level", 0) <= 1) {
        traits["base_off"] = true;
        ask.labels << tr("Switching off this trait: %1 DPS");
        ask.builds = {*build_, without};
        return ask;
    }
    const nlohmann::json nodes = traits.value("nodes", nlohmann::json::array());
    std::set<std::string> picked;
    for (const auto& n : nodes) picked.insert(n.value("name", ""));
    if (!picked.erase(name.toStdString())) {
        QString instead;
        const nlohmann::json with = withTrait(name, instead);
        if (with.is_null()) return ask;   // no way to it from the picks made
        ask.labels << (instead.isEmpty() ? tr("Picking this trait: %1 DPS") : tr("Picking this instead of %2: %1 DPS").replace("%2", lang::name(instead)));
        ask.builds = {*build_, with};
        return ask;
    }
    std::string base;
    std::map<long long, std::string> names;
    for (const auto& n : (*t)["nodes"]) {
        names[n.value("id", 0LL)] = n.value("name", "");
        if (n.value("required_level", 0) <= 1) base = n.value("name", "");
    }
    if (const auto& links = t->value("tree_links", nlohmann::json::array()); !links.empty()) {
        std::set<std::string> reached = {base};
        for (bool grew = true; grew;) {
            grew = false;
            for (const auto& l : links) {
                const std::string& child = names[l.value("child", 0LL)];
                if (reached.contains(names[l.value("parent", 0LL)]) && picked.contains(child) && reached.insert(child).second) grew = true;
            }
        }
        std::erase_if(picked, [&](const std::string& n) { return !reached.contains(n); });
    }
    const nlohmann::json three = traits.value("picks", nlohmann::json::array());
    if (std::find(three.begin(), three.end(), name.toStdString()) != three.end()) picked.erase(traits.value("extra_pick", ""));
    nlohmann::json kept = nlohmann::json::array();
    for (const auto& n : nodes)
        if (picked.contains(n.value("name", ""))) kept.push_back(n);
    traits["nodes"] = kept;
    ask.labels << tr("Removing this trait: %1 DPS");
    ask.builds = {*build_, without};
    return ask;
}

// The build with the trait picked, as clickTrait picks it, and the pick it takes the place of. In a linked tree with no pick left it
// takes the last pick it could be; later picks it no longer leads to go. Null when it cannot be picked.
nlohmann::json HeroEditor::withTrait(const QString& name, QString& instead) {
    const nlohmann::json* t = tree();
    nlohmann::json copy = *build_;
    nlohmann::json& traits = copy["traits"];
    const auto put = [&](nlohmann::json& at) {
        instead = at.is_string() ? qs(at.get<std::string>()) : QString();
        at = name.toStdString();
    };
    const auto& links = t->value("tree_links", nlohmann::json::array());
    if (fourthOptions_.contains(name)) {
        put(traits["extra_pick"]);
    } else {
        int free = -1, last = -1, second = -1;
        for (int i = 0; i < 3; ++i) {
            if (picks_[i]->findData(name) > 0) {
                last = i;
                if (free < 0 && traits["picks"][i] == "") free = i;
            }
            if (picksB_[i]->findData(name) > 0) second = i;
        }
        if (free < 0) free = last;
        if (free < 0 && second < 0) return nullptr;
        put(free >= 0 ? traits["picks"][free] : traits["picks_b"][second]);
        if (!links.empty()) {
            std::map<long long, std::string> names;
            std::set<std::string> taken;
            for (const auto& n : (*t)["nodes"]) {
                names[n.value("id", 0LL)] = n.value("name", "");
                if (n.value("required_level", 0) <= 1) taken.insert(n.value("name", ""));
            }
            const auto reached = [&](const std::string& pick) {
                return !taken.contains(pick) && std::ranges::any_of(links, [&](const auto& l) {
                    return names[l.value("child", 0LL)] == pick && taken.contains(names[l.value("parent", 0LL)]);
                });
            };
            for (auto& pick : traits["picks"]) {
                const std::string text = pick.is_string() ? pick.get<std::string>() : "";
                if (reached(text)) taken.insert(text);
                else pick = "";
            }
            const bool full = std::ranges::none_of(traits["picks"], [](const auto& pick) { return pick == ""; });
            if (traits.contains("extra_pick") && (!full || !reached(traits.value("extra_pick", "")))) traits.erase("extra_pick");
        }
    }
    nlohmann::json* const own = build_;
    build_ = &copy;
    writeTraits();
    build_ = own;
    return copy;
}

QString HeroEditor::traitDpsText(const QString& name) {
    const DpsAsk ask = traitAsk(name);
    return dpsOf_ ? dpsLinesText(dpsLines(ask, dpsOfAll(ask, dpsOf_))) : QString();
}

// A memory's card as the game's: the name on a header of its rarity's colour, Revived, the slot it goes in, its
// Enhancement Level and the trait level it gives, its base stat (with the revival boost or the Special slot's
// reduction), the revival line, then the fixed and random affixes with their tier diamonds.
void HeroEditor::memoryRows(const nlohmann::json& build, const nlohmann::json& entry, int slot, ItemCard& card) const {
    const MemoryView v = viewOf(crafting_, entry, slot == 3 ? baseSlotIn(build).factor : 1.0);
    const auto group = [&](int section, const QString& heading, const QStringList& lines, const QColor& marker) {
        for (const QString& l : lines) {
            ItemCard::Row row;
            row.text = lang::text(l);
            row.section = section;
            row.marker = marker;
            card.rows.push_back(std::move(row));
            card.headings[section] = heading;
        }
    };
    card.bands = true;
    if (!v.base.isEmpty()) group(1, tr("Base stat"), {v.baseNote.isEmpty() ? v.base : v.base + " " + v.baseNote}, {});
    for (const auto& [tier, text] : v.fixed) group(2, tr("Fixed affixes"), text.split(" | "), tierColor(tier));
    for (const auto& [tier, text] : v.random) group(3, v.randomNote.isEmpty() ? tr("Random affixes") : tr("Random affixes") + " " + v.randomNote, text.split(" | "), tierColor(tier));
    if (!v.revival.isEmpty()) group(4, v.revivalName.isEmpty() ? tr("Memory Revival") : tr("Memory Revival") + ": " + lang::name(v.revivalName), revivalShown(v.revivalName, v.revival), {});
    if (!v.custom.isEmpty()) group(5, tr("Custom affixes"), v.custom, {});
}

void HeroEditor::fillMemoryCard(const MemoryView& v, int slot) {
    auto* layout = static_cast<QVBoxLayout*>(card_->layout());
    const QString header = v.rarity >= 0 ? rarityHeader(v.rarity) : "#4a4a4a";
    card_->setStyleSheet(QString("#heroCard { border-radius: " + QString::number(theme::radius()) + "px; border: 1px solid #5a4a46; background: qlineargradient(x1:0, y1:0, x2:0, y2:1, "
                                 "stop:0 %1, stop:0.24 #2c2624, stop:1 #24201f); }")
                             .arg(header));
    auto* head = new QHBoxLayout;
    auto* titles = new QVBoxLayout;
    static const char* kTitle[] = {"#e2e2e2", "#9fe4ee", "#cdb6f4", "#f6dc6a", "#ff8a78"};
    titles->addWidget(cardName(lang::name(v.name), QString("color: %1;").arg(v.rarity >= 0 ? kTitle[v.rarity] : "#e2e2e2"), 1.5));
    titles->addWidget(cardText(v.rarity >= 0 ? tr("%1  |  Hero Memories").arg(rarityShown(v.rarity)) : tr("Hero Memories (custom affixes)"),
                               "color: #b8aea6;"));
    if (!v.revival.isEmpty())
        titles->addWidget(cardText(tr("Revived"),
                                   "color: #ffffff; background: #2a64d8; padding: 2px 8px;"), 0, Qt::AlignLeft);
    head->addLayout(titles, 1);
    auto* icon = new QLabel;
    const QPixmap picture = memoryImage(v.name.toStdString());
    if (!picture.isNull()) icon->setPixmap(picture.scaled(64, 64, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    icon->setStyleSheet("background: transparent;");
    head->addWidget(icon, 0, Qt::AlignTop);
    layout->addLayout(head);
    layout->addWidget(cardRule());
    int type = 0;
    for (int t = 0; t < 3; ++t)
        if (v.name == kMemoryNames[t]) type = t;
    layout->addWidget(cardText(tr("Installable Slot No. %1%2").arg(type + 1).arg(slot == 3 ? tr("  (in the Special slot)") : ""),
                               "color: #5ec8e8;", 1.1));
    layout->addWidget(cardRule());
    if (v.rarity >= 0)
        layout->addWidget(cardText(tr("Enhancement Level %1/%2").arg(v.level).arg(kCap[v.rarity]), "color: #ece6de;", 1.1));
    layout->addWidget(cardText(tr("Trait Level  +%1").arg(v.traitLevel), "color: #ece6de;", 1.1));
    layout->addWidget(cardRule());
    auto addRow = [&](const QString& text, const QColor& mark, const QString& note) {
        auto* row = new QHBoxLayout;
        QString html = keywords::html(lang::text(text));
        if (!note.isEmpty()) html += QString(" <span style='color:#5ec8e8;'><u>%1</u></span>").arg(note);
        auto* label = cardText(html, "color: #ece6de;", 1.05);
        label->setTextFormat(Qt::RichText);
        if (mark.isValid()) {
            // The diamond centred on the affix's first line (owner, 2026-10-31: it sat above the text).
            auto* d = new QLabel;
            d->setPixmap(diamond(mark));
            d->setStyleSheet("background: transparent;");
            d->setContentsMargins(0, std::max(0, (QFontMetrics(label->font()).height() - 14) / 2), 0, 0);
            row->addWidget(d, 0, Qt::AlignTop);
        }
        row->addWidget(label, 1, Qt::AlignTop);
        layout->addLayout(row);
    };
    if (!v.base.isEmpty()) {
        addRow(v.base, QColor(), v.baseNote);
        layout->addWidget(cardRule());
    }
    if (!v.revival.isEmpty()) {
        QString name = v.revivalName.isEmpty() ? tr("Memory Revival") : lang::name(v.revivalName);
        layout->addWidget(cardName(name, "color: #ff6a5a; text-decoration: underline;", 1.05));
        for (const QString& l : revivalShown(v.revivalName, v.revival)) layout->addWidget(cardText(l, "color: #d8c8c0;"));
        layout->addWidget(cardRule());
    }
    for (const auto& [tier, text] : v.fixed) addRow(text, tierColor(tier), {});
    if (!v.fixed.empty() && !v.random.empty()) layout->addWidget(cardRule());
    for (const auto& [tier, text] : v.random) addRow(text, tierColor(tier), v.randomNote);
    for (const QString& l : v.custom) addRow(l, QColor(), {});
    if (v.rarity >= 0 && v.fixed.empty() && v.random.empty()) layout->addWidget(cardText(tr("No affixes yet"), "color: #9a928a;"));
}

void HeroEditor::showMemoryCard(int slot) {
    if (!build_ || slot < 0 || slot >= static_cast<int>((*build_)["hero_memories"].size())) return;
    clearCard();
    const nlohmann::json& entry = memory(slot);
    if (emptyMemory(entry)) {
        card_->setStyleSheet("#heroCard { border-radius: " + QString::number(theme::radius()) + "px; border: 1px solid #4a4a56; background: #1e1f28; }");
        card_->layout()->addWidget(cardText(tr("%1 slot").arg(slotShown(slot)), "color: #ece6de;", 1.3));
        card_->layout()->addWidget(cardText(tr("No memory. Click to pick or make a %1.").arg(memoryShown(memoryType(slot))),
                                            "color: #b8b2c4;"));
    } else {
        fillMemoryCard(viewOf(entry, slot), slot);
    }
    showCardAt(anchor_);
}

// A trait's card as the game's: its icon and name, its level, the level's text, and the memory that levels it.
namespace {
// What a trait's effect does, from the parts the game's text has in the running language.
QString traitEffect(const SkillsEditor::TraitSkill& e) {
    if (lang::english()) return e.text;
    const QString skill = lang::skill(e.skill);
    switch (e.slot) {
    case 1: return HeroEditor::tr("Replaces the skill in the second Active Skill slot with %1").arg(skill);
    case 2:
        return lang::line("-15% Movement Speed") + "\n" + HeroEditor::tr("Replaces the skill in the third Active Skill slot with %1").arg(skill);
    default: return HeroEditor::tr("Replaces the skill in the fourth Active Skill slot with %1").arg(skill);
    }
}
// "Spacetime Dictator" -> "Spacetime Dictator: Replaces the skill in the second Active Skill slot with Stasis Vault".
QString serverLine(const std::string& line) {
    for (const SkillsEditor::TraitSkill& e : SkillsEditor::traitSkills())
        if (line == e.effect) return QString("%1: %2").arg(lang::text(qs(line)), traitEffect(e));
    return lang::text(qs(line));
}
} // namespace

void HeroEditor::showTraitCard(QString name) {
    const nlohmann::json* t = tree();
    if (!t || !build_) return;
    const nlohmann::json* node = nodeNamed(*t, name.toStdString());
    if (!node) return;
    clearCard();
    if (anchor_.isNull())
        for (int k = 0; k < static_cast<int>(board_->nodes().size()); ++k)
            if (board_->nodes()[k].name == name) anchor_ = QRect(board_->mapToGlobal(board_->nodeRect(k).topLeft()), board_->nodeRect(k).size());
    card_->setStyleSheet(QString("#heroCard { border-radius: " + QString::number(theme::radius()) + "px; border: 1px solid %1; background: qlineargradient(x1:0, y1:0, x2:0, y2:1, "
                                 "stop:0 #262c44, stop:1 #1a1d2c); }")
                             .arg(accent_.name()));
    auto* layout = static_cast<QVBoxLayout*>(card_->layout());
    int level = 0;
    for (const auto& n : (*build_)["traits"].value("nodes", nlohmann::json::array()))
        if (n.value("name", "") == name.toStdString()) level = n.value("level", 1);
    const bool base = node->value("required_level", 0) <= 1;
    auto* icon = new QLabel;
    const QPixmap picture = heroTraitImage(t->value("slug", ""), name.toStdString());
    if (!picture.isNull()) icon->setPixmap(picture.scaled(76, 76, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    icon->setAlignment(Qt::AlignCenter);
    icon->setStyleSheet("background: transparent;");
    layout->addWidget(icon);
    auto* title = cardName(lang::name(name), "color: #f2eef8; font-weight: bold;", 1.45);
    title->setAlignment(Qt::AlignCenter);
    layout->addWidget(title);
    const bool off = (base || level > 0) && baseTraitOff();
    auto* sub = cardText(off && base   ? tr("Switched off  |  click to switch it on")
                         : off         ? tr("Off with the base trait  |  Trait Level %1").arg(level)
                         : level > 0   ? tr("Trait Level %1").arg(level)
                                       : tr("Not picked  |  needs level %1").arg(node->value("required_level", 0)),
                         off ? "color: #e0a050;" : "color: #a8a6b8;", 1.1);
    sub->setAlignment(Qt::AlignCenter);
    layout->addWidget(sub);
    layout->addWidget(cardRule());
    layout->addWidget(cardText(tr("Level details"), "color: #a8a6b8;", 1.1));
    const int shown = std::max(level, 1);
    for (const auto& lv : node->value("levels", nlohmann::json::array())) {
        if (lv.value("level", 0) != shown) continue;
        for (const auto& a : lv.value("affix", nlohmann::json::array()))
            if (a.is_string()) layout->addWidget(cardText(lang::line(qs(a.get<std::string>())), "color: #ecebf2;", 1.08));
        // The node's named effects (tlidb's server lines): Youga's slot skills say what they replace.
        for (const auto& a : lv.value("server_affix", nlohmann::json::array()))
            if (a.is_string()) layout->addWidget(cardText(serverLine(a.get<std::string>()), "color: #ecebf2;", 1.08));
        QStringList ingredients;
        for (const auto& ing : lv.value("ingredients", nlohmann::json::array())) ingredients << lang::name(qs(ing.value("name", "")));
        if (!ingredients.isEmpty())
            layout->addWidget(cardText(tr("Ingredients: ") + ingredients.join(", "), "color: #8ee08a;"));
    }
    if (level == 0) layout->addWidget(cardText(tr("Shown at level 1. Click to pick it."), "color: #8a88a0;"));
    if (off) layout->addWidget(cardText(tr("These lines do not count while the base trait is switched off."), "color: #8a88a0;"));
    else if (base) layout->addWidget(cardText(tr("Click to switch it off."), "color: #8a88a0;"));
    // The memory that levels it.
    int memorySlot = -1;
    if (base) memorySlot = baseSlot().open && (*build_)["hero_memories"].size() > 3 ? 3 : -1;
    const auto& traits = (*build_)["traits"];
    for (int i = 0; i < 3; ++i) {
        if (traits.value("picks", nlohmann::json::array()).size() > static_cast<std::size_t>(i) && traits["picks"][i] == name.toStdString())
            memorySlot = i;
        if (traits.value("picks_b", nlohmann::json::array()).size() > static_cast<std::size_t>(i) &&
            traits["picks_b"][i] == name.toStdString())
            memorySlot = i;
    }
    if (memorySlot >= 0) {
        layout->addWidget(cardRule());
        layout->addWidget(cardText(tr("Matched Memory"), "color: #a8a6b8;"));
        auto* row = new QHBoxLayout;
        auto* m = new QLabel;
        const std::string type = kMemoryNames[memoryType(memorySlot)];
        const QPixmap mp = memoryImage(type);
        if (!mp.isNull()) m->setPixmap(mp.scaled(30, 30, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        m->setStyleSheet("background: #5a1a16; border-radius: 15px;");
        row->addWidget(m);
        const nlohmann::json& entry = memory(memorySlot);
        QString text = emptyMemory(entry) ? tr("No %1 worn").arg(lang::name(qs(type)))
                       : entry.contains("memory") ? tr("%1 Level%2").arg(lang::name(qs(type))).arg(entry["memory"].value("level", 1))
                                                  : lang::name(qs(type));
        row->addWidget(cardText(text, "color: #ecebf2;", 1.1), 1);
        layout->addLayout(row);
    }
    if (dpsOf_) {
        const std::optional<DpsLines> lines = dpsAsker_->ask(*build_, "trait:" + name, [&] { return traitAsk(name); });
        if (lines && !lines->empty()) {
            layout->addWidget(cardRule());
            layout->addWidget(cardText(dpsLinesHtml(*lines), "color: #ecebf2;", 1.08));
        }
    }
    cardTrait_ = name;
    showCardAt(anchor_);
}

void HeroEditor::showCardAt(const QRect& anchor) {
    // Its real size (the fixed width, the height of the new content), so a card to the left of the anchor stays clear of it.
    fitHoverCard(card_);
    const QSize size = card_->size();
    QRect screen = QGuiApplication::primaryScreen() ? QGuiApplication::primaryScreen()->availableGeometry() : QRect(0, 0, 1920, 1080);
    if (QScreen* s = QGuiApplication::screenAt(anchor.center())) screen = s->availableGeometry();
    QPoint at(anchor.right() + 12, anchor.top());
    if (at.x() + size.width() > screen.right()) at.setX(anchor.left() - 12 - size.width());
    at.setY(std::clamp(at.y(), screen.top(), std::max(screen.top(), screen.bottom() - size.height())));
    card_->move(keywords::place(card_, at, size));
    card_->show();
    card_->raise();
}

void HeroEditor::showTraitCardAt(const QString& name, const QRect& anchor) {
    anchor_ = anchor;
    showTraitCard(name);
}

void HeroEditor::showMemoryCardAt(int slot, const QRect& anchor) {
    anchor_ = anchor;
    showMemoryCard(slot);
}

void HeroEditor::hideHoverCard() { card_->hide(); }

QStringList HeroEditor::traitLines(const std::string& tree, const std::string& name, int level) const {
    QStringList out;
    for (const auto& t : traitData_) {
        const nlohmann::json* node = t.value("slug", "") == tree ? nodeNamed(t, name) : nullptr;
        if (!node) continue;
        for (const auto& lv : node->value("levels", nlohmann::json::array())) {
            if (lv.value("level", 0) != std::max(level, 1)) continue;
            for (const auto& a : lv.value("affix", nlohmann::json::array()))
                if (a.is_string()) out << lang::line(qs(a.get<std::string>()));
            for (const auto& a : lv.value("server_affix", nlohmann::json::array()))
                if (a.is_string()) out << serverLine(a.get<std::string>());
        }
    }
    return out;
}

std::vector<HeroEditor::WornMemory> HeroEditor::wornMemories() const {
    std::vector<WornMemory> out;
    if (!build_ || !build_->contains("hero_memories")) return out;
    const auto& memories = (*build_)["hero_memories"];
    const int worn = memories.size() > 3 && baseSlot().open ? 4 : 3;
    for (int i = 0; i < worn && i < static_cast<int>(memories.size()); ++i) {
        if (emptyMemory(memories[i])) continue;
        const MemoryView v = viewOf(memories[i], i);
        QString label = v.name.isEmpty() ? QString(kMemoryNames[memoryType(i)]) : v.name;
        if (v.rarity >= 0 && v.rarity < 5) label = QString(kRarities[v.rarity]) + " " + label;
        if (v.level > 0) label += QString("  Lv. %1").arg(v.level);
        out.push_back({i, memoryImage(kMemoryNames[memoryType(i)]), label, v.rarity, v.level, v.rarity >= 0 ? slotFill(v.rarity) : QColor("#3a3f4a")});
    }
    return out;
}

int HeroEditor::memorySlotFor(const QString& trait) const {
    const nlohmann::json* t = tree();
    if (!build_ || !t) return -1;
    const nlohmann::json* node = nodeNamed(*t, trait.toStdString());
    if (!node) return -1;
    int slot = -1;
    if (node->value("required_level", 0) <= 1)
        slot = baseSlot().open && build_->value("hero_memories", nlohmann::json::array()).size() > 3 ? 3 : -1;
    const nlohmann::json traits = build_->value("traits", nlohmann::json::object());
    for (const char* key : {"picks", "picks_b"}) {
        const nlohmann::json picks = traits.value(key, nlohmann::json::array());
        for (int i = 0; i < 3 && i < static_cast<int>(picks.size()); ++i)
            if (picks[i].is_string() && picks[i].get<std::string>() == trait.toStdString()) slot = i;
    }
    return slot;
}

QStringList HeroEditor::boardTraits() const {
    QStringList out;
    for (const BoardNode& n : board_->nodes()) {
        if (n.kind == BoardNode::Memory) continue;
        if (n.kind == BoardNode::Group && !n.picked) {
            out << n.name + "|group";
            continue;
        }
        out << n.name + (n.picked ? QString("|picked|%1").arg(n.level) : n.locked ? "|locked" : "|open");
    }
    return out;
}

// Picks or unpicks a trait, as the board's click: a picked trait comes off (the picks that hang on it in a tree
// follow, as refreshPicks drops what is no longer reachable); another goes into the first pick that offers it.
bool HeroEditor::clickTrait(const QString& name) {
    if (!build_ || !tree()) return false;
    const auto& traits = (*build_)["traits"];
    for (int i = 0; i < 3; ++i) {
        if (traits["picks"].size() > static_cast<std::size_t>(i) && qs(traits["picks"][i].get<std::string>()) == name) {
            picks_[i]->setCurrentIndex(0);
            return true;
        }
        const auto& second = traits.value("picks_b", nlohmann::json::array());
        if (second.size() > static_cast<std::size_t>(i) && second[i].is_string() && qs(second[i].get<std::string>()) == name) {
            picksB_[i]->setCurrentIndex(0);
            return true;
        }
    }
    // The fourth trait: unpicked by a click on it, picked by a click on a reachable node once the three are made.
    if (const QString extra = qs(traits.value("extra_pick", "")); !extra.isEmpty() && extra == name) {
        (*build_)["traits"].erase("extra_pick");
        writeTraits();
        refreshPicks();
        emit changed();
        return true;
    }
    if (fourthOptions_.contains(name)) {
        (*build_)["traits"]["extra_pick"] = name.toStdString();
        writeTraits();
        refreshPicks();
        emit changed();
        return true;
    }
    const bool linked = !tree()->value("tree_links", nlohmann::json::array()).empty();
    for (int i = 0; i < 3; ++i) {
        const bool free = !linked || traits["picks"].size() <= static_cast<std::size_t>(i) || traits["picks"][i].get<std::string>().empty();
        if (free && picks_[i]->findData(name) > 0) {
            picks_[i]->setCurrentIndex(picks_[i]->findData(name));
            return true;
        }
        if (picksB_[i]->findData(name) > 0) {
            picksB_[i]->setCurrentIndex(picksB_[i]->findData(name));
            return true;
        }
    }
    return false;
}

void HeroEditor::resetTraits() {
    if (!build_) return;
    (*build_)["traits"]["picks"] = nlohmann::json::array({"", "", ""});
    (*build_)["traits"]["picks_b"] = nlohmann::json::array({"", "", ""});
    (*build_)["traits"].erase("extra_pick");
    openGroup_ = -1;
    writeTraits();
    refreshPicks();
    emit changed();
}

bool HeroEditor::baseTraitOff() const {
    return build_ && build_->contains("traits") && (*build_)["traits"].is_object() && (*build_)["traits"].value("base_off", false);
}

// One Undo step. Switched back on, the field goes: a build with the base trait on reads as before.
void HeroEditor::toggleBaseTrait() {
    if (!build_ || !tree()) return;
    nlohmann::json& traits = (*build_)["traits"];
    if (baseTraitOff()) traits.erase("base_off");
    else traits["base_off"] = true;
    card_->hide();
    refreshPicks();
    refreshScent();
    emit changed();
}

QString HeroEditor::treeShorthand(const std::string& slug) const {
    const auto table = crafting_.find("hero_shorthand_owner");
    if (table == crafting_.end()) return {};
    return qs(table->value("traits", nlohmann::json::object()).value(slug, ""));
}

QString HeroEditor::treeTitle(const std::string& slug) const {
    const QString name = lang::name(qs(slug).replace('_', ' '));
    const QString shorthand = treeShorthand(slug);
    return shorthand.isEmpty() ? name : shorthand + QString(" ") + QChar(0x00B7) + " " + name;
}

void HeroEditor::chooseTree(const QString& slug) {
    if (!build_) return;
    const nlohmann::json* chosen = nullptr;
    for (const auto& t : traitData_)
        if (qs(t.value("slug", "")) == slug) chosen = &t;
    if (!chosen || slug.toStdString() == (*build_)["traits"].value("tree", "")) return;
    updating_ = true;
    hero_->setCurrentIndex(std::max(0, hero_->findData(qs(chosen->value("hero", "")))));
    refreshTrees();
    tree_->setCurrentIndex(std::max(0, tree_->findData(slug)));
    updating_ = false;
    (*build_)["hero"] = chosen->value("hero", "");
    (*build_)["traits"]["tree"] = slug.toStdString();
    (*build_)["traits"]["picks"] = nlohmann::json::array({"", "", ""});
    (*build_)["traits"]["picks_b"] = nlohmann::json::array({"", "", ""});
    (*build_)["traits"].erase("extra_pick");
    openGroup_ = -1;
    writeTraits();
    refreshPicks();
    refreshRevival(true);
    applyTheme();
    refreshScent();
    emit changed();
}

// Every hero's trait tree as a portrait tile; the build's has the "E".
QDialog* HeroEditor::changeHeroDialog() {
    auto* d = new QDialog(this);
    d->setWindowTitle(tr("Change Hero"));
    auto* v = new QVBoxLayout(d);
    v->addWidget(new QLabel(tr("Pick a hero's trait tree. Double-click one, or select it and press OK. The traits picked so far are "
                            "cleared; the memories stay.")));
    auto* grid = new TileGrid;
    auto* scroll = new QScrollArea;
    scroll->setWidget(grid);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    v->addWidget(scroll, 1);
    auto* chosen = new QLabel;
    QFont f = chosen->font();
    f.setPointSizeF(f.pointSizeF() * 1.3);
    chosen->setFont(f);
    v->addWidget(chosen);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    v->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, d, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, d, &QDialog::reject);
    const std::string current = build_ ? (*build_)["traits"].value("tree", "") : "";
    d->setProperty("tree", qs(current));
    std::vector<ItemTile*> tiles;
    long long id = 0;
    // Each hero's trees in their shorthands' order (owner, 2026-12-04: Gemma G1, G2, G3; tlidb lists hers the other
    // way), the heroes as tlidb lists them.
    std::map<std::string, int> heroOrder;
    std::vector<const nlohmann::json*> trees;
    for (const auto& t : traitData_) {
        heroOrder.emplace(t.value("hero", ""), static_cast<int>(heroOrder.size()));
        trees.push_back(&t);
    }
    std::stable_sort(trees.begin(), trees.end(), [&](const nlohmann::json* a, const nlohmann::json* b) {
        const int ha = heroOrder[a->value("hero", "")], hb = heroOrder[b->value("hero", "")];
        if (ha != hb) return ha < hb;
        return treeShorthand(a->value("slug", "")) < treeShorthand(b->value("slug", ""));
    });
    for (const nlohmann::json* tree : trees) {
        const nlohmann::json& t = *tree;
        const QString slug = qs(t.value("slug", ""));
        const QString label = heroTitle(t.value("hero", "")) + "\n" + treeTitle(slug.toStdString());
        auto* tile = new ItemTile;
        tile->setItem(++id, "legendary", heroImage(slug.toStdString()), label);
        tile->setToolTip(QString(label).replace('\n', ": "));
        tile->setDraggable(false);
        tile->setCorner(slug.toStdString() == current ? "E" : "");
        tile->setCaption(treeShorthand(slug.toStdString()));
        tile->setTint(treeColour(&t));
        tile->setSelected(slug.toStdString() == current);
        connect(tile, &ItemTile::clicked, d, [d, slug, label, tile, grid, chosen] {
            d->setProperty("tree", slug);
            for (ItemTile* other : grid->tiles()) other->setSelected(other == tile);
            chosen->setText(QString(label).replace('\n', "  |  "));
        });
        connect(tile, &ItemTile::hovered, d, [label, chosen] { chosen->setText(QString(label).replace('\n', "  |  ")); });
        connect(tile, &ItemTile::doubleClicked, d, [d, slug] {
            d->setProperty("tree", slug);
            d->accept();
        });
        tiles.push_back(tile);
    }
    grid->setTiles(tiles);
    for (const auto& t : traitData_)
        if (t.value("slug", "") == current) chosen->setText(heroTitle(t.value("hero", "")) + "  |  " + treeTitle(current));
    // Tall enough for every tree's tile, so it needs no scrollbar (owner, 2026-10-31).
    d->resize(900, 720);
    return d;
}

// The portrait takes up to 30% of the page's width, between 150 and 300 px, so a small window leaves the trait board
// room (owner, 2026-11-01: in a small window the picture took most of the tab).
void HeroEditor::fitPortrait() {
    if (!traitPage_) return;
    const int width = std::clamp(traitPage_->width() * 3 / 10, 150, 300);
    // Its least width stays the smallest portrait's, so the page can still be narrowed past the current one.
    portrait_->setMinimumSize(150, width * 340 / 300);
    portrait_->setMaximumSize(width, width * 340 / 300);
    portrait_->resize(width, width * 340 / 300);
    heroName_->setMaximumWidth(width);
    if (!portraitPicture_.isNull())
        portrait_->setPixmap(portraitPicture_.scaled(width - 10, width - 10, Qt::KeepAspectRatio, Qt::SmoothTransformation));
}

QColor HeroEditor::treeColour(const nlohmann::json* t) const {
    const std::string slug = t ? t->value("slug", "") : "";
    static std::map<std::string, QColor> cache;
    if (!cache.contains(slug)) {
        QPixmap baseIcon;
        if (t)
            for (const auto& n : (*t)["nodes"])
                if (n.value("required_level", 0) <= 1) baseIcon = heroTraitImage(slug, n.value("name", ""));
        cache[slug] = treeAccent(baseIcon);
        // A tree whose page the game colours otherwise than its base icon (hero_tree_layouts_owner.json "accent").
        const auto layouts = crafting_.find("hero_tree_layouts_owner");
        if (layouts != crafting_.end() && layouts->contains(slug)) {
            const QColor own(qs(layouts->at(slug).value("accent", "")));
            if (own.isValid()) cache[slug] = own;
        }
    }
    return cache[slug];
}

void HeroEditor::applyTheme() {
    if (!build_) return;
    const nlohmann::json* t = tree();
    const std::string slug = t ? t->value("slug", "") : "";
    accent_ = treeColour(t);
    float h, s, v;
    accent_.getHsvF(&h, &s, &v);
    const QColor top = QColor::fromHsvF(h, 0.5f, 0.11f), bottom = QColor::fromHsvF(h, 0.55f, 0.26f);
    page_->setStyleSheet(QString("#heroPage { background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 %1, stop:1 %2); }")
                             .arg(top.name(), bottom.name()));
    portraitPicture_ = t ? heroImage(slug) : QPixmap();
    if (portraitPicture_.isNull()) portrait_->setText(t ? tr("(No picture)") : tr("No hero"));
    fitPortrait();
    portrait_->setStyleSheet(QString("QLabel { border: 1px solid %1; color: #b8b2c4; background: qradialgradient(cx:0.5, cy:0.45, "
                                     "radius:0.7, fx:0.5, fy:0.45, stop:0 %2, stop:1 %3); }")
                                 .arg(accent_.name(), QColor::fromHsvF(h, 0.6f, 0.45f).name(), top.name()));
    heroName_->setText(t ? heroTitle(t->value("hero", "")) : tr("No hero"));
    treeName_->setText(treeTitle(slug));
    board_->setAccent(accent_);
}

// The board for the build's trait tree. Trees with links are drawn as the game's tree (base in the middle, each
// trait reachable from the base or a picked trait, the memory slots along the bottom); the others as the game's
// columns: base trait in its swirl, then for levels 45, 60 and 75 a column with its traits above and below the
// memory that levels them. Creative Genius has two trait groups per column: a group's traits open as orbs.
namespace {

// Where the game draws a linked tree's traits, when the owner has measured it (hero_tree_layouts_owner.json, in the
// screenshot's pixels): scaled round the board's base point. Trees without one keep the spread layout.
class TreeLayout {
public:
    TreeLayout(const nlohmann::json& crafting, const std::string& slug, const std::string& base, QPointF centre)
        : centre_(centre + QPointF(0, -12)) {   // a little higher: its lowest curve clears the memories' captions
        const auto all = crafting.find("hero_tree_layouts_owner");
        if (all == crafting.end() || !all->is_object() || !all->contains(slug)) return;
        tree_ = &all->at(slug);
        if (!point("nodes", base, base_)) tree_ = nullptr;
        // A tree drawn off its base (the base at its top or bottom) names the point that goes to the board's centre.
        if (tree_ && tree_->contains("centre")) {
            const nlohmann::json& c = tree_->at("centre");
            if (c.is_array() && c.size() == 2) base_ = QPointF(c[0].get<double>(), c[1].get<double>());
        }
        if (tree_) scale_ = tree_->value("scale", kScale);
    }
    explicit operator bool() const { return tree_ != nullptr; }
    // Moves `at` to the trait's measured place (left as it is when the trait is not measured).
    void place(const std::string& name, QPointF& at) const {
        QPointF p;
        if (point("nodes", name, p)) at = board(p);
    }
    // The control point of a link the game draws curved; false for a straight one.
    bool bend(const std::string& from, const std::string& to, QPointF& via) const {
        QPointF p;
        if (!point("bends", from + "|" + to, p)) return false;
        via = board(p);
        return true;
    }

private:
    static constexpr double kScale = 0.52;   // screenshot pixels to board units (a tree's "scale" overrides it)
    bool point(const char* table, const std::string& key, QPointF& out) const {
        if (!tree_ || !tree_->contains(table)) return false;
        const nlohmann::json& t = tree_->at(table);
        const auto it = t.find(key);
        if (it == t.end() || !it->is_array() || it->size() != 2) return false;
        out = QPointF((*it)[0].get<double>(), (*it)[1].get<double>());
        return true;
    }
    QPointF board(QPointF p) const { return centre_ + (p - base_) * scale_; }
    const nlohmann::json* tree_ = nullptr;
    double scale_ = kScale;
    QPointF centre_, base_;
};

}   // namespace

void HeroEditor::refreshBoard() {
    if (!build_ || !board_) return;
    const nlohmann::json* t = tree();
    if (!t) {
        board_->setScene({}, {}, tr("Pick a hero with Change Hero"), false, {});
        return;
    }
    const std::string slug = t->value("slug", "");
    const auto& traits = (*build_)["traits"];
    std::map<std::string, int> levels;
    for (const auto& n : traits.value("nodes", nlohmann::json::array())) levels[n.value("name", "")] = n.value("level", 1);
    auto pickAt = [&](const char* key, int i) {
        const auto& a = traits.value(key, nlohmann::json::array());
        return a.size() > static_cast<std::size_t>(i) && a[i].is_string() ? a[i].get<std::string>() : std::string();
    };
    std::map<std::string, int> pickSlot;
    for (int i = 0; i < 3; ++i) {
        if (!pickAt("picks", i).empty()) pickSlot[pickAt("picks", i)] = i;
        if (!pickAt("picks_b", i).empty()) pickSlot[pickAt("picks_b", i)] = i;
    }
    const auto& memories = (*build_)["hero_memories"];
    const bool special = baseSlot().open && memories.size() > 3;
    std::string baseName;
    long long baseId = 0;
    for (const auto& n : (*t)["nodes"])
        if (n.value("required_level", 0) <= 1) {
            baseName = n.value("name", "");
            baseId = n.value("id", 0LL);
        }
    auto memoryNode = [&](int slot, QPointF at, const QString& caption) {
        BoardNode m;
        m.kind = BoardNode::Memory;
        m.name = caption;
        m.at = at;
        m.radius = 38;
        m.tier = slot;
        if (slot < static_cast<int>(memories.size()) && !emptyMemory(memories[slot])) {
            m.icon = memoryImage(memories[slot].value("name", ""));
            if (memories[slot].contains("memory")) m.fill = slotFill(std::clamp(memories[slot]["memory"].value("rarity", 4), 0, 4));
            m.revived = memories[slot].contains("revival");
            m.below = memories[slot].contains("memory") ? tr("Lv %1").arg(memories[slot]["memory"].value("level", 1)) : tr("Custom");
        }
        return m;
    };
    auto traitNode = [&](const std::string& name, QPointF at, double radius) {
        BoardNode n;
        n.name = qs(name);
        n.icon = heroTraitImage(slug, name);
        n.at = at;
        n.radius = radius;
        n.picked = levels.contains(name) && !baseTraitOff();   // the picks go off with the base trait (owner, 2026-12-08)
        n.level = n.picked ? levels[name] : 0;
        n.dim = !n.picked;
        return n;
    };
    std::vector<BoardNode> nodes;
    std::vector<BoardLink> links;
    QString footer;
    const bool linked = !t->value("tree_links", nlohmann::json::array()).empty();
    if (linked) {
        std::map<long long, std::vector<long long>> children;
        std::map<long long, long long> parent;
        std::map<long long, std::string> names;
        for (const auto& n : (*t)["nodes"]) names[n.value("id", 0LL)] = n.value("name", "");
        for (const auto& l : (*t)["tree_links"]) {
            children[l.value("parent", 0LL)].push_back(l.value("child", 0LL));
            parent[l.value("child", 0LL)] = l.value("parent", 0LL);
        }
        for (auto& [id, list] : children) std::sort(list.begin(), list.end());
        // Leaves spread evenly round the base; a trait sits at the middle of its leaves, further out the deeper it is.
        std::vector<long long> leaves;
        std::map<long long, int> depth;
        std::function<void(long long, int)> walk = [&](long long id, int d) {
            depth[id] = d;
            if (children[id].empty()) leaves.push_back(id);
            for (long long c : children[id]) walk(c, d + 1);
        };
        walk(baseId, 0);
        std::map<long long, double> angle;
        for (std::size_t k = 0; k < leaves.size(); ++k) angle[leaves[k]] = 120.0 + 300.0 * (k + 0.5) / leaves.size();
        std::function<double(long long)> angleOf = [&](long long id) {
            if (angle.contains(id)) return angle[id];
            double sum = 0;
            for (long long c : children[id]) sum += angleOf(c);
            return angle[id] = children[id].empty() ? 0.0 : sum / children[id].size();
        };
        const QPointF centre(520, 255);
        const double radii[] = {0, 150, 250, 350, 420};
        const TreeLayout layout(crafting_, slug, baseName, centre);
        std::map<long long, int> index;
        for (const auto& [id, d] : depth) {
            const double a = angleOf(id) * std::numbers::pi / 180.0;
            const double r = radii[std::min(d, 4)];
            QPointF at = d == 0 ? centre : QPointF(centre.x() + r * std::cos(a), centre.y() + r * 0.62 * std::sin(a));
            layout.place(names[id], at);
            BoardNode n = traitNode(names[id], at, layout ? (d == 0 ? 48 : 34) : d == 0 ? 56 : 38);
            if (d == 0) {
                n.picked = !baseTraitOff();
                n.dim = baseTraitOff();
                n.level = levels.contains(names[id]) ? levels[names[id]] : 1;
                if (special) n.badge = memoryImage(kMemoryNames[baseSlot().type]);
            } else {
                const bool parentPicked = levels.contains(names[parent[id]]);
                n.locked = !n.picked && !parentPicked;
                n.dim = !n.picked && !n.locked;
                if (n.picked && pickSlot.contains(names[id])) n.badge = memoryImage(kMemoryNames[pickSlot[names[id]]]);
                else if (n.picked && fourthTraitOpen() && names[id] == traits.value("extra_pick", "")) n.revived = true;
            }
            index[id] = static_cast<int>(nodes.size());
            nodes.push_back(n);
        }
        for (const auto& [child, par] : parent) {
            if (!index.contains(child) || !index.contains(par)) continue;
            links.push_back({index[par], index[child], !baseTraitOff() && levels.contains(names[par]) && levels.contains(names[child])});
            links.back().bent = layout.bend(names[par], names[child], links.back().via);
        }
        const double y = 548;
        if (special) nodes.push_back(memoryNode(3, QPointF(250, y), slotShown(3)));
        for (int i = 0; i < 3; ++i) nodes.push_back(memoryNode(i, QPointF((special ? 450 : 350) + i * 210, y), slotShown(i)));
        int open = 0;
        for (int i = 0; i < 3; ++i) open += pickAt("picks", i).empty() ? 1 : 0;
        if (fourthTraitOpen() && traits.value("extra_pick", "").empty()) ++open;
        footer = tr("Available Traits: %1").arg(open);
    } else {
        const QPointF basePoint(190, 300);
        BoardNode base = traitNode(baseName, basePoint, 58);
        base.picked = !baseTraitOff();
        base.dim = baseTraitOff();
        base.level = levels.contains(baseName) ? levels[baseName] : 1;
        nodes.push_back(base);
        if (special) nodes.push_back(memoryNode(3, QPointF(190, 500), slotShown(3)));
        for (int i = 0; i < 3; ++i) {
            const double x = 470 + i * 205;
            const int memoryIndex = static_cast<int>(nodes.size());
            nodes.push_back(memoryNode(i, QPointF(x, 300), ""));
            QStringList groupA, groupB;
            for (int k = 1; k < picks_[i]->count(); ++k) groupA << picks_[i]->itemData(k).toString();
            for (int k = 1; k < picksB_[i]->count(); ++k) groupB << picksB_[i]->itemData(k).toString();
            auto addTrait = [&](const QString& name, QPointF at, int group) {
                BoardNode n = traitNode(name.toStdString(), at, 50);
                n.hex = true;
                n.tier = i;
                n.group = group;
                links.push_back({memoryIndex, static_cast<int>(nodes.size()), n.picked});
                nodes.push_back(n);
            };
            if (groupB.isEmpty()) {
                const double ys[] = {140, 460, 70, 530};
                for (int k = 0; k < groupA.size() && k < 4; ++k) addTrait(groupA[k], QPointF(x, ys[k]), 0);
                continue;
            }
            for (int g = 0; g < 2; ++g) {
                const QStringList& options = g == 0 ? groupA : groupB;
                const QPointF at(x, g == 0 ? 140 : 460);
                if (options.size() == 1) {
                    addTrait(options[0], at, g);
                    continue;
                }
                const QString chosen = qs(pickAt(g == 0 ? "picks" : "picks_b", i));
                BoardNode n = traitNode((chosen.isEmpty() ? options[0] : chosen).toStdString(), at, 50);
                n.kind = BoardNode::Group;
                n.hex = true;
                n.tier = i;
                n.group = g;
                if (chosen.isEmpty()) {
                    n.picked = false;
                    n.dim = true;
                    n.level = 0;
                    n.name = options.join(" / ");
                }
                links.push_back({memoryIndex, static_cast<int>(nodes.size()), n.picked});
                nodes.push_back(n);
                if (openGroup_ == i * 2 + g)
                    for (int k = 0; k < options.size(); ++k) {
                        const double spread = options.size() == 1 ? 0 : (k / double(options.size() - 1) - 0.5) * 120.0;
                        const double a = ((g == 0 ? -90.0 : 90.0) + spread) * std::numbers::pi / 180.0;
                        BoardNode o = traitNode(options[k].toStdString(), at + QPointF(82 * std::cos(a), 82 * std::sin(a)), 24);
                        o.kind = BoardNode::Option;
                        o.tier = i;
                        o.group = g;
                        nodes.push_back(o);
                    }
            }
        }
    }
    // Ranger of Glory's Special Ammo slots round the base trait, as in the game (owner, 2026-11-08): one slot on top,
    // two above and below, three as top, bottom left and bottom right.
    if (const std::vector<int> ammoAt = ammoSlots(); !ammoAt.empty()) {
        QPointF centre(190, 300);
        double baseRadius = 58;
        for (const BoardNode& n : nodes)
            if (n.kind == BoardNode::Trait && n.name == qs(baseName)) {
                centre = n.at;
                baseRadius = n.radius;
            }
        const double d = baseRadius + 42;
        const std::vector<std::vector<QPointF>> at = {
            {{0, -d}}, {{0, -d}, {0, d}}, {{0, -d}, {-d * 0.87, d * 0.5}, {d * 0.87, d * 0.5}}};
        for (std::size_t k = 0; k < ammoAt.size(); ++k) {
            BoardNode a;
            a.kind = BoardNode::Ammo;
            a.tier = ammoAt[k];
            a.name = specialAmmo(ammoAt[k]);
            if (!a.name.isEmpty() && skills_)
                a.icon = skillIcon(skills_->contains(a.name.toStdString()) ? &(*skills_)[a.name.toStdString()] : nullptr, a.name);
            a.at = centre + at[ammoAt.size() - 1][k];
            a.radius = 30;
            nodes.push_back(a);
        }
    }
    addTraitSlot(nodes);
    int revivedWorn = 0;
    for (int s = 0; s < 3 && s < static_cast<int>(memories.size()); ++s) revivedWorn += memories[s].contains("revival") ? 1 : 0;
    if (revivedWorn > 1)
        footer = (footer.isEmpty() ? QString() : footer + "    ") + tr("Only one revived memory can be worn: take one off");
    board_->setScene(nodes, links, footer, !linked, QPointF(190, 300));
}

void HeroEditor::boardClicked(int index) {
    if (index < 0 || index >= static_cast<int>(board_->nodes().size())) return;
    const BoardNode n = board_->nodes()[index];
    card_->hide();
    if (n.kind == BoardNode::Ammo) {
        SkillCard::hideNow();
        openAmmoPicker(n.tier);
        return;
    }
    if (n.kind == BoardNode::SkillSlot) {
        SkillCard::hideNow();
        openTraitSlotPicker();
        return;
    }
    if (n.kind == BoardNode::Memory) {
        closeOtherMemorySlots(n.tier);
        QDialog* d = memoryInventoryDialog(n.tier);
        d->show();
        d->raise();
        d->activateWindow();
        return;
    }
    if (n.kind == BoardNode::Group) {
        openGroup_ = openGroup_ == n.tier * 2 + n.group ? -1 : n.tier * 2 + n.group;
        refreshBoard();
        return;
    }
    if (n.kind == BoardNode::Option) openGroup_ = -1;
    if (const nlohmann::json* node = tree() ? nodeNamed(*tree(), n.name.toStdString()) : nullptr;
        node && node->value("required_level", 0) <= 1) {
        toggleBaseTrait();   // on by default; a click switches it off or back on
        return;
    }
    if (!clickTrait(n.name)) refreshBoard();
}

// Special Ammo slots: Ammo Expert opens slots 1 and 2, Well Prepared slot 3, in the Ranger of Glory tree.
std::vector<int> HeroEditor::ammoSlotsOf(const nlohmann::json& build) {
    if (!build.contains("traits") || !build["traits"].is_object() || build["traits"].value("tree", "") != "Ranger_of_Glory") return {};
    std::set<std::string> picked;
    for (const auto& n : build["traits"].value("nodes", nlohmann::json::array()))
        if (n.is_object()) picked.insert(n.value("name", ""));
    std::vector<int> open;
    if (picked.contains("Ammo Expert")) open = {0, 1};
    if (picked.contains("Well Prepared")) open.push_back(2);
    return open;
}

nlohmann::json HeroEditor::specialAmmoEntry(const nlohmann::json& build, int slot) {
    if (!build.contains("traits") || !build["traits"].is_object()) return {};
    const auto a = build["traits"].value("special_ammo", nlohmann::json::array());
    if (!a.is_array() || slot < 0 || slot >= static_cast<int>(a.size())) return {};
    if (a[slot].is_string()) return {{"name", a[slot].get<std::string>()}};
    return a[slot].is_object() && !a[slot].value("name", "").empty() ? a[slot] : nlohmann::json();
}

std::vector<int> HeroEditor::ammoSlots() const { return build_ ? ammoSlotsOf(*build_) : std::vector<int>{}; }

QString HeroEditor::specialAmmo(int slot) const {
    if (!build_) return {};
    const nlohmann::json entry = specialAmmoEntry(*build_, slot);
    return entry.is_object() ? qs(entry.value("name", "")) : QString();
}

// A slot's supports (tlidb: the support must be able to support Projectile Skills, and one already on the skill panel
// gives nothing): every support but Activation Mediums and other slot-bound ones, those that do not fit a Projectile main
// skill, those on the main skill and those in the other slots. Slot 3 also lists the main skill's own Magnificent and Noble
// supports: each supports one skill by its card, so another skill's gives nothing (a player's report, 2026-12-31). With no
// Projectile main skill picked yet, those of every Projectile skill.
QStringList HeroEditor::ammoOptionsOf(const nlohmann::json& build, const nlohmann::json& skillsData, int slot) {
    if (slot < 0 || slot > 2) return {};
    const nlohmann::json skills = build.value("skills", nlohmann::json::object());
    const std::string main = skills.is_object() ? skills.value("main", "") : "";
    auto hasTag = [](const nlohmann::json& card, const char* tag) {
        const auto tags = card.value("tags", nlohmann::json::array());
        return std::find(tags.begin(), tags.end(), tag) != tags.end();
    };
    const bool projectileMain = skillsData.contains(main) && hasTag(skillsData[main], "Projectile");
    std::set<std::string> taken;
    if (skills.is_object())
        for (const auto& s : skills.value("active", nlohmann::json::array()))
            if (s.is_object() && s.value("name", "") == main) {
                for (const auto& sup : s.value("supports", nlohmann::json::array()))
                    if (sup.is_object()) taken.insert(sup.value("name", ""));
                break;   // the main skill is the first copy
            }
    for (int k = 0; k < 3; ++k)
        if (const nlohmann::json e = specialAmmoEntry(build, k); k != slot && e.is_object()) taken.insert(e.value("name", ""));
    QStringList out;
    for (const auto& [name, card] : skillsData.items()) {
        if (!hasTag(card, "Support") || hasTag(card, "Activation Medium") || card.contains("granted_by") || taken.contains(name)) continue;
        const bool canvas = name.ends_with("(Noble)") || name.ends_with("(Magnificent)");
        if (canvas) {
            const std::string base = name.substr(0, name.find(':'));
            if (slot != 2 || !skillsData.contains(base) || !hasTag(skillsData[base], "Projectile")) continue;
            if (projectileMain && tob::skillFamily(skillsData, base) != tob::skillFamily(skillsData, main)) continue;
        } else {
            bool bound = false;
            for (const auto& block : card.value("description", nlohmann::json::array()))
                for (const auto& line : block)
                    bound = bound || (line.is_string() && line.get<std::string>().find("only be installed in the") != std::string::npos);
            if (bound) continue;
        }
        if (projectileMain && !ammoFits(build, skillsData, name)) continue;
        out << qs(name);
    }
    out.sort();
    return out;
}

bool HeroEditor::ammoFits(const nlohmann::json& build, const nlohmann::json& skillsData, const std::string& support) {
    const nlohmann::json skills = build.value("skills", nlohmann::json::object());
    const std::string main = skills.is_object() ? skills.value("main", "") : "";
    if (main.empty()) return true;
    std::vector<std::string> linked;   // without the greyed out ones
    for (const auto& s : skills.value("active", nlohmann::json::array()))
        if (s.is_object() && s.value("name", "") == main) {
            const nlohmann::json list = s.value("supports", nlohmann::json::array());
            const std::vector<bool> works = tob::fittingSupports(skillsData, main, list);
            for (std::size_t k = 0; k < works.size(); ++k)
                if (works[k] && list[k].is_object()) linked.push_back(list[k].value("name", ""));
            break;
        }
    return tob::supportFits(skillsData, main, support, nullptr, linked) != tob::SupportFit::DoesNotFit;
}

DpsRanker::Job HeroEditor::ammoRankJob(const std::function<double(const nlohmann::json&)>& dps, const nlohmann::json& build,
                                       const nlohmann::json& skillsData, int slot, const QStringList& names) {
    if (!dps) return {};
    // Made here: a Magnificent or Noble support's rolls need a widget.
    std::vector<nlohmann::json> builds;
    for (const QString& name : names) {
        builds.push_back(build);
        putSpecialAmmo(builds.back(), skillsData, slot, name);
    }
    return [dps, build, builds = std::move(builds), names](const std::atomic<bool>& cancel) {
        std::map<QString, double> out;
        const double base = dpsrank::dpsOrNaN(dps, build);
        if (!(base > 0.0)) return out;
        std::vector<double> change(builds.size(), std::numeric_limits<double>::quiet_NaN());
        dpsrank::onWorkers(builds.size(), cancel, [&](std::size_t i) { change[i] = dpsrank::dpsOrNaN(dps, builds[i]) / base - 1.0; });
        for (std::size_t i = 0; i < change.size(); ++i) out[names[static_cast<qsizetype>(i)]] = change[i];
        return out;
    };
}

QStringList HeroEditor::ammoOptions(int slot) const { return build_ && skills_ ? ammoOptionsOf(*build_, *skills_, slot) : QStringList{}; }

// Stored like a linked support: a Magnificent or Noble one with 5 stars and its best tier's top rolls, as the Skills tab
// starts one. Putting back the same support keeps its level and rolls.
bool HeroEditor::putSpecialAmmo(nlohmann::json& build, const nlohmann::json& skillsData, int slot, const QString& support) {
    const std::vector<int> open = ammoSlotsOf(build);
    if (std::find(open.begin(), open.end(), slot) == open.end()) return false;
    if (!support.isEmpty() && !ammoOptionsOf(build, skillsData, slot).contains(support)) return false;
    nlohmann::json& a = build["traits"]["special_ammo"];
    if (!a.is_array()) a = nlohmann::json::array();
    while (a.size() < 3) a.push_back(nullptr);
    if (support.isEmpty()) {
        a[slot] = nullptr;
        return true;
    }
    if (const nlohmann::json old = specialAmmoEntry(build, slot); old.is_object() && old.value("name", "") == support.toStdString()) {
        a[slot] = old;
        return true;
    }
    nlohmann::json entry = {{"name", support.toStdString()}};
    if ((support.endsWith("(Magnificent)") || support.endsWith("(Noble)")) && skillsData.contains(support.toStdString())) {
        const nlohmann::json& card = skillsData[support.toStdString()];
        entry["stars"] = 5;
        if (!card.value("tiers", nlohmann::json::array()).empty()) entry["tier"] = card["tiers"].back().value("tier", "");
        QStringList templ;
        for (const auto& l : canvasLines(card, entry.value("tier", ""))) templ << qs(l);
        RollEditor roll;
        roll.setText(templ.join(" | "));
        entry["values"] = roll.values();
        nlohmann::json lines = nlohmann::json::array();
        for (const QString& l : roll.resolved().split(" | "))
            if (!l.isEmpty()) lines.push_back(l.toStdString());
        entry["lines"] = lines;
    }
    a[slot] = entry;
    return true;
}

bool HeroEditor::setSpecialAmmo(int slot, const QString& support) {
    if (!build_ || !skills_ || !putSpecialAmmo(*build_, *skills_, slot, support)) return false;
    refreshBoard();
    emit changed();
    return true;
}

void HeroEditor::openAmmoPicker(int slot) {
    if (!skills_) return;
    std::vector<SkillPicker::Option> options;
    for (const QString& name : ammoOptions(slot)) options.push_back({name});
    SkillPicker picker(*skills_, tr("Special Ammo slot %1").arg(slot + 1), std::move(options), this);
    picker.setRemovable(!specialAmmo(slot).isEmpty());
    if (dpsOf_)
        picker.setRanker([this, slot](int, const std::vector<SkillPicker::Placement>&, const QStringList& names, int) {
            return ammoRankJob(dpsOf_, *build_, *skills_, slot, names);
        }, slot);
    if (picker.exec() != QDialog::Accepted) return;
    if (picker.removeChosen()) setSpecialAmmo(slot, QString());
    else if (!picker.picked().isEmpty()) setSpecialAmmo(slot, picker.picked().front());
}

QString HeroEditor::traitSlotSkill() const {
    if (!build_ || !build_->contains("traits") || !tree()) return {};
    const auto slot = tob::traitSkillSlot(*tree(), (*build_)["traits"]);
    return slot ? qs(slot->skill) : QString();
}

QString HeroEditor::traitSlotSupport() const {
    const std::string skill = traitSlotSkill().toStdString();
    if (skill.empty()) return {};
    const nlohmann::json held = (*build_)["traits"].value("skill_slots", nlohmann::json::object());
    return held.is_object() && held.contains(skill) && held[skill].is_object() ? qs(held[skill].value("name", "")) : QString();
}

// Every support and Activation Medium but those made for one skill or one slot of a skill (Magnificent, Noble) and those
// an item gives. Which of them the game lets in is not known yet (owner, 2026-12-31: to be checked in game).
QStringList HeroEditor::traitSlotOptions() const {
    QStringList out;
    if (!skills_ || traitSlotSkill().isEmpty()) return out;
    for (const auto& [name, card] : skills_->items()) {
        const auto tags = card.value("tags", nlohmann::json::array());
        auto has = [&](const char* tag) { return std::find(tags.begin(), tags.end(), tag) != tags.end(); };
        if (!has("Support") || card.contains("granted_by") || name.ends_with("(Noble)") || name.ends_with("(Magnificent)")) continue;
        bool bound = false;
        if (!has("Activation Medium"))   // theirs is a skill's first slot; the trait's line names them
            for (const auto& block : card.value("description", nlohmann::json::array()))
                for (const auto& line : block)
                    bound = bound || (line.is_string() && line.get<std::string>().find("only be installed in the") != std::string::npos);
        if (!bound) out << qs(name);
    }
    out.sort();
    return out;
}

bool HeroEditor::setTraitSlot(const QString& support) {
    const std::string skill = traitSlotSkill().toStdString();
    if (skill.empty() || (!support.isEmpty() && !traitSlotOptions().contains(support))) return false;
    if (support == traitSlotSupport()) return true;
    nlohmann::json& traits = (*build_)["traits"];
    nlohmann::json& held = traits["skill_slots"];
    if (!held.is_object()) held = nlohmann::json::object();
    if (support.isEmpty()) held.erase(skill);
    else held[skill] = {{"name", support.toStdString()}};
    if (held.empty()) traits.erase("skill_slots");
    refreshBoard();
    emit changed();
    return true;
}

// The slot's hex, up and to the right of the trait that gives it.
void HeroEditor::addTraitSlot(std::vector<BoardNode>& nodes) const {
    if (!build_ || !build_->contains("traits") || !tree()) return;
    const auto slot = tob::traitSkillSlot(*tree(), (*build_)["traits"]);
    if (!slot) return;
    for (const BoardNode& n : nodes) {
        if ((n.kind != BoardNode::Trait && n.kind != BoardNode::Group) || !n.picked || n.name != qs(slot->trait)) continue;
        BoardNode s;
        s.kind = BoardNode::SkillSlot;
        s.name = traitSlotSupport();
        if (!s.name.isEmpty() && skills_) {
            const std::string name = s.name.toStdString();
            s.icon = skillIcon(skills_->contains(name) ? &(*skills_)[name] : nullptr, s.name);
        }
        s.radius = 28;
        s.at = n.at + QPointF(n.radius + 26, -(n.radius * 0.5 + 12));
        nodes.push_back(s);
        return;
    }
}

void HeroEditor::openTraitSlotPicker() {
    if (!skills_) return;
    std::vector<SkillPicker::Option> options;
    for (const QString& name : traitSlotOptions()) options.push_back({name});
    SkillPicker picker(*skills_, tr("Skill Slot of %1").arg(lang::skill(traitSlotSkill())), std::move(options), this);
    picker.setRemovable(!traitSlotSupport().isEmpty());
    if (picker.exec() != QDialog::Accepted) return;
    if (picker.removeChosen()) setTraitSlot(QString());
    else if (!picker.picked().isEmpty()) setTraitSlot(picker.picked().front());
}

void HeroEditor::showTraitSlotCard(const BoardNode& n) {
    const QString title = tr("Skill Slot of %1").arg(lang::skill(traitSlotSkill()));
    if (!n.name.isEmpty() && skills_) {
        card_->hide();
        const std::string name = n.name.toStdString();
        SkillCard::showFor(skills_->contains(name) ? &(*skills_)[name] : nullptr, n.name, 20,
                           title + ". " + tr("Click to change or remove it."), anchor_, nullptr, board_->screen());
        return;
    }
    clearCard();
    card_->setStyleSheet(QString("#heroCard { border-radius: " + QString::number(theme::radius()) + "px; border: 1px solid %1; background: #1e2130; }").arg(accent_.name()));
    card_->layout()->addWidget(cardText(title, "color: #a8a6b8;"));
    card_->layout()->addWidget(cardText(tr("Empty"), "color: #ecebf2;", 1.1));
    card_->layout()->addWidget(cardText(tr("Click to pick a support or an Activation Medium."), "color: #8a88a0;"));
    showCardAt(anchor_);
}

void HeroEditor::boardHovered(int index) {
    SkillCard::hideCard();   // a Special Ammo slot's support card, if one is up
    if (index < 0 || index >= static_cast<int>(board_->nodes().size())) {
        card_->hide();
        return;
    }
    const BoardNode& n = board_->nodes()[index];
    const QRect r = board_->nodeRect(index);
    anchor_ = QRect(board_->mapToGlobal(r.topLeft()), r.size());
    if (n.kind == BoardNode::Memory) {
        showMemoryCard(n.tier);
        return;
    }
    if (n.kind == BoardNode::SkillSlot) {
        showTraitSlotCard(n);
        return;
    }
    if (n.kind == BoardNode::Ammo && !n.name.isEmpty() && skills_) {
        // The support's own hover card, as on the Skills tab (a Magnificent or Noble one with its stars and lines).
        card_->hide();
        const nlohmann::json& entries = (*build_)["traits"].value("special_ammo", nlohmann::json::array());
        nlohmann::json entry = n.tier < static_cast<int>(entries.size()) ? entries[n.tier] : nlohmann::json();
        if (entry.is_string()) entry = {{"name", entry.get<std::string>()}};
        const SkillCard::Roll roll = entry.is_object() ? supportRollOf(*skills_, entry) : SkillCard::Roll{};
        const bool rolled = roll.stars > 0 || !roll.rolled.empty();
        const std::string name = n.name.toStdString();
        SkillCard::showFor(skills_->contains(name) ? &(*skills_)[name] : nullptr, n.name, rolled ? 0 : 20,
                           tr("Special Ammo slot %1. Click to change or remove it.").arg(n.tier + 1), anchor_,
                           rolled ? &roll : nullptr, board_->screen());
        return;
    }
    if (n.kind == BoardNode::Ammo) {
        clearCard();
        card_->setStyleSheet(QString("#heroCard { border-radius: " + QString::number(theme::radius()) + "px; border: 1px solid %1; background: #1e2130; }").arg(accent_.name()));
        card_->layout()->addWidget(cardText(tr("Special Ammo slot %1").arg(n.tier + 1), "color: #a8a6b8;"));
        card_->layout()->addWidget(cardText(n.name.isEmpty() ? tr("Empty") : lang::skill(n.name), "color: #ecebf2;", 1.1));
        if (n.tier == 2)
            card_->layout()->addWidget(cardText(tr("Also takes Projectile skills' Magnificent and Noble supports."), "color: #8a88a0;"));
        card_->layout()->addWidget(cardText(n.name.isEmpty() ? tr("Click to pick a support.") : tr("Click to change or remove it."),
                                            "color: #8a88a0;"));
        showCardAt(anchor_);
        return;
    }
    if (n.kind == BoardNode::Group && !n.picked) {
        clearCard();
        card_->setStyleSheet(QString("#heroCard { border-radius: " + QString::number(theme::radius()) + "px; border: 1px solid %1; background: #1e2130; }").arg(accent_.name()));
        card_->layout()->addWidget(cardText(tr("Choose one of"), "color: #a8a6b8;"));
        for (const QString& name : n.name.split(" / ")) card_->layout()->addWidget(cardName(lang::name(name), "color: #ecebf2;", 1.1));
        card_->layout()->addWidget(cardText(tr("Click to open them."), "color: #8a88a0;"));
        showCardAt(anchor_);
        return;
    }
    showTraitCard(n.name);
}

// The Enhancing window's card and lists for the slot's worn memory.
void HeroEditor::refreshEnhancing(int i) {
    if (!build_ || !enhancing_[i] || i >= static_cast<int>((*build_)["hero_memories"].size())) return;
    MemoryPanel& p = panels_[i];
    const nlohmann::json& entry = memory(i);
    const bool built = entry.contains("memory");
    const MemoryView v = viewOf(entry, i);
    const int rarity = p.rarity->currentIndex();
    const int fixedCount = built ? kFixed[rarity] : 0;
    const int randomRows = built ? kRandomMax[rarity] : 0;
    const int randomOpen = built ? randomCount(rarity, p.level->value()) : 0;
    if (affixRow_[i] < 2 ? affixRow_[i] >= fixedCount : affixRow_[i] - 2 >= randomOpen)
        affixRow_[i] = affixRow_[i] >= 2 && randomOpen > 0 ? 2 : fixedCount > 0 ? 0 : 2;

    auto* layout = static_cast<QVBoxLayout*>(enhanceCard_[i]->layout());
    clearBox(layout);
    for (QPointer<ModDpsLabel>& l : affixDps_[i]) l.clear();
    auto* header = new QWidget;
    header->setStyleSheet(QString("background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 %1, stop:1 #2a1412);")
                              .arg(v.rarity >= 0 ? rarityHeader(v.rarity) : "#4a4a4a"));
    auto* headRow = new QHBoxLayout(header);
    auto* icon = new QLabel;
    const QPixmap picture = memoryImage(v.name.toStdString());
    if (!picture.isNull()) icon->setPixmap(picture.scaled(84, 84, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    icon->setStyleSheet("background: transparent;");
    headRow->addWidget(icon);
    auto* titles = new QVBoxLayout;
    titles->addWidget(cardName(lang::name(v.name), "color: #ffffff; font-weight: bold;", 1.4));
    titles->addWidget(cardText(tr("Trait Level: %1").arg(v.traitLevel), "color: #f0e8e0;", 1.05));
    headRow->addLayout(titles, 1);
    layout->addWidget(header);
    auto section = [&](const QString& text) {
        auto* l = cardText(text, "color: #c9b98f; font-weight: bold; padding: 4px 10px 0 10px;", 1.2);
        layout->addWidget(l);
    };
    if (!built) {
        section(tr("Custom affixes"));
        for (const QString& l : v.custom) layout->addWidget(cardText(lang::line(l), "color: #ece6da; padding: 0 12px;"));
        layout->addWidget(cardText(tr("Kept as typed. Switch Memory Upgrade to \"Built from its pools\" to craft it."),
                                   "color: #9a9284; padding: 4px 12px;"));
    } else {
        section(lang::name("Base Stats"));
        auto* baseRow = new QHBoxLayout;
        baseRow->setContentsMargins(0, 0, 20, 0);
        baseRow->addWidget(cardText(lang::line(v.base) + (v.baseNote.isEmpty() ? QString() : "  " + v.baseNote),
                                    "color: #f4eee2; font-weight: bold; padding: 0 12px;", 1.05), 1);
        baseRow->addWidget(affixDps(i, 4));
        layout->addLayout(baseRow);
        AffixRow* rows[] = {&p.fixed[0], &p.fixed[1], &p.random[0], &p.random[1]};
        auto addRow = [&](int r, bool open) {
            AffixRow& row = *rows[r];
            const QString tierText = row.tier->currentData().toString();
            QString text = row.roll->text().isEmpty()
                               ? tr("(Empty)  -  pick an affix on the right")
                               : lang::text(r < 2 ? row.roll->resolved()
                                                  : resolveScaled(row.roll->text(), row.roll->values(), i == 3 ? baseSlot().factor : 1.0));
            if (!open) text = tr("Unlocks at Enhancement Level %1").arg(r == 2 ? 20 : 40);
            auto* button = new QPushButton;
            button->setCursor(Qt::PointingHandCursor);
            const bool selected = affixRow_[i] == r;
            button->setStyleSheet(QString("QPushButton { text-align: left; padding: 8px 10px; border: %1; background: %2; color: %3; }"
                                          "QPushButton:hover { background: #3c3832; }")
                                      .arg(selected ? "2px solid #4cc060" : "1px solid #4a453d", selected ? "#1f3a22" : "#302d28",
                                           open ? "#f0eadf" : "#7a7366"));
            auto* inner = new QHBoxLayout(button);
            inner->setContentsMargins(8, 4, 8, 4);
            if (open && !tierText.isEmpty() && !row.roll->text().isEmpty()) {
                auto* box = new QLabel;
                box->setPixmap(tierBox("T" + tierText, tierColor(tierText.toInt())));
                box->setStyleSheet("background: transparent; border: none;");
                inner->addWidget(box);
            }
            auto* label = new QLabel(text);
            label->setWordWrap(true);
            label->setStyleSheet(QString("background: transparent; border: none; color: %1; font-weight: bold;").arg(open ? "#f0eadf" : "#7a7366"));
            label->setAttribute(Qt::WA_TransparentForMouseEvents);
            inner->addWidget(label, 1);
            if (open && !row.roll->text().isEmpty()) inner->addWidget(affixDps(i, r));
            button->setMinimumHeight(label->sizeHint().height() + 18);
            button->setEnabled(open);
            connect(button, &QPushButton::clicked, this, [this, i, r] { selectAffix(i, r); });
            auto* holder = new QWidget;
            auto* h = new QHBoxLayout(holder);
            h->setContentsMargins(10, 0, 10, 0);
            h->addWidget(button);
            layout->addWidget(holder);
        };
        if (fixedCount > 0) {
            section(lang::name("Fixed Affix"));
            for (int r = 0; r < fixedCount; ++r) addRow(r, true);
        }
        if (randomRows > 0) {
            section(lang::name("Random Affix") + (v.randomNote.isEmpty() ? QString() : "  " + v.randomNote));
            for (int r = 0; r < randomRows; ++r) addRow(2 + r, r < randomOpen);
        }
    }
    layout->addStretch();

    // Reconstruction: what the selected affix can become, with the best tier each reaches at this rarity.
    const bool canRebuild = built && (affixRow_[i] < 2 ? affixRow_[i] < fixedCount : affixRow_[i] - 2 < randomOpen);
    AffixRow* rows[] = {&p.fixed[0], &p.fixed[1], &p.random[0], &p.random[1]};
    AffixRow& row = *rows[std::clamp(affixRow_[i], 0, 3)];
    const char* kind = affixRow_[i] < 2 ? "Fixed Affix" : "Random Affix";
    possible_[i]->clear();
    const QString needle = possibleSearch_[i]->text().trimmed();
    if (canRebuild) {
        for (int k = 0; k < row.family->count(); ++k) {
            const QString key = row.family->itemData(k).toString();
            const QString label = k == 0 ? tr("(Empty: no affix)") : row.family->itemText(k);
            if (!needle.isEmpty() && !label.contains(needle, Qt::CaseInsensitive) &&   // either language finds it
                !QString(key).replace("#", "X").contains(needle, Qt::CaseInsensitive))
                continue;
            auto* item = new QListWidgetItem(label);
            item->setData(Qt::UserRole, key);
            int best = 99;
            for (const auto& a : pool(crafting_, memoryType(i), kind)) {
                const int tier = std::atoi(a.value("tier", "9").c_str());
                if (tier >= kBestTier[rarity] && familyKey(qs(a.value("text", ""))) == key) best = std::min(best, tier);
            }
            if (k > 0 && best < 99) item->setIcon(QIcon(tierBox("T" + QString::number(best), tierColor(best))));
            if (key == row.family->currentData().toString()) {
                QFont f = item->font();
                f.setBold(true);
                item->setFont(f);
                item->setBackground(QColor(60, 120, 70, 90));
            }
            possible_[i]->addItem(item);
        }
    }
    possible_[i]->setEnabled(canRebuild);
    possibleSearch_[i]->setEnabled(canRebuild);
    clearBox(tierRow_[i]->layout());
    if (canRebuild && !row.roll->text().isEmpty())
        for (int k = 0; k < row.tier->count(); ++k) {
            auto* b = new QToolButton;
            const QString tier = row.tier->itemData(k).toString();
            b->setIcon(QIcon(tierBox("T" + tier, tierColor(tier.toInt()), 1.2)));
            b->setIconSize(QSize(44, 26));
            b->setToolTip(row.tier->itemText(k));
            b->setCheckable(true);
            b->setChecked(k == row.tier->currentIndex());
            b->setAutoRaise(true);
            QComboBox* tiers = row.tier;
            connect(b, &QToolButton::clicked, this, [tiers, k] { tiers->setCurrentIndex(k); });
            tierRow_[i]->layout()->addWidget(b);
        }
    static_cast<QHBoxLayout*>(tierRow_[i]->layout())->addStretch();
    for (int r = 0; r < 4; ++r) rollBoxes_[i][r]->setVisible(canRebuild && r == affixRow_[i]);

    // Memory Upgrade: the rarity tiles (the Special slot's above its limit greyed) and the level's cap.
    customNote_[i]->setVisible(!built);
    const int maxRarity = i == 3 ? baseSlot().maxRarity : 4;
    const std::string type = kMemoryNames[memoryType(i)];
    for (int r = 0; r < 5; ++r) {
        ItemTile* tile = rarityTiles_[i][r];
        tile->setItem(r + 1, tileRarity(r), memoryImage(type), rarityShown(r));
        tile->setSelected(r == rarity);
        tile->setDisabledText(r > maxRarity ? tr("Above the Special slot's %1").arg(rarityShown(maxRarity)) : QString());
    }
    levelCap_[i]->setText(QString("/ %1").arg(kCap[rarity]));
    revivalBoxes_[i]->setEnabled(i < 3);
    if (modDps_) modDps_->refresh();
}

void HeroEditor::defaultRollChanged() {
    if (modDps_) modDps_->refresh();
}

void HeroEditor::selectAffix(int slot, int row) {
    affixRow_[slot] = std::clamp(row, 0, 3);
    refreshEnhancing(slot);
}

QStringList HeroEditor::possibleAffixes(int slot) const {
    QStringList out;
    for (int k = 0; k < possible_[slot]->count(); ++k) out << possible_[slot]->item(k)->text();
    return out;
}

void HeroEditor::reconstruct(int slot, const QString& family) {
    MemoryPanel& p = panels_[slot];
    AffixRow* rows[] = {&p.fixed[0], &p.fixed[1], &p.random[0], &p.random[1]};
    QComboBox* box = rows[std::clamp(affixRow_[slot], 0, 3)]->family;
    const int index = box->findData(family);
    if (index >= 0) box->setCurrentIndex(index);
}

// --- Scent Bottle (Sage) ------------------------------------------------------------------------

std::vector<QStringList> HeroEditor::ingredientSlots(const QString& bottle) const {
    if (!build_) return {};
    for (const Bottle& b : scentBottles(*build_, traitData_))
        if (b.kind == bottle) return b.pickers;
    return {};
}

void HeroEditor::pickIngredient(const QString& bottle, int k, const QString& ingredient) {
    if (!build_) return;
    for (const Bottle& b : scentBottles(*build_, traitData_)) {
        if (b.kind != bottle) continue;
        if (!(*build_)["skills"].is_object()) return;
        nlohmann::json& active = (*build_)["skills"]["active"];
        if (!active.is_array() || b.slot - 1 >= static_cast<int>(active.size()) || !active[b.slot - 1].is_object()) return;
        nlohmann::json list = active[b.slot - 1].value("ingredients", nlohmann::json::array());
        while (list.size() < b.pickers.size()) list.push_back("");
        if (k < 0 || k >= static_cast<int>(list.size())) return;
        list[k] = ingredient.toStdString();
        active[b.slot - 1]["ingredients"] = list;
        refreshScent();
        emit changed();
        return;
    }
}

void HeroEditor::showScentPage(bool on) {
    refreshScent();
    pageTabs_->setCurrentIndex(on && pageTabs_->isTabVisible(1) ? 1 : 0);
}

void HeroEditor::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    refreshScent();
    refreshBoard();   // the Skills tab may have changed the Special Ammo slots
}

// Sage's Scent Bottles as the game's page: the Elixir in the bottle's Active Skill slot in the middle and an
// Ingredient slot for each Ingredient the traits give. An amber note says what keeps them from working.
void HeroEditor::refreshScent() {
    if (!build_) return;
    const std::vector<Bottle> bottles = scentBottles(*build_, traitData_);
    pageTabs_->setTabVisible(1, !bottles.empty());
    if (bottles.empty() && pageTabs_->currentIndex() == 1) pageTabs_->setCurrentIndex(0);
    QLayout* row = scentBody_->layout();
    clearBox(row);
    const nlohmann::json* t = tree();
    // By value: the slot buttons' clicks call it after this function has returned.
    auto ingredientText = [this, t](const QString& name) {
        if (!t) return QString();
        for (const auto& want : (*build_)["traits"].value("nodes", nlohmann::json::array())) {
            const nlohmann::json* node = nodeNamed(*t, want.value("name", ""));
            if (!node) continue;
            for (const auto& lv : node->value("levels", nlohmann::json::array()))
                if (lv.value("level", 0) == want.value("level", 1))
                    for (const auto& ing : lv.value("ingredients", nlohmann::json::array()))
                        if (qs(ing.value("name", "")) == name) return lang::name(qs(ing.value("kind", ""))) + ": " + lang::text(qs(ing.value("text", "")));
        }
        return QString();
    };
    for (const Bottle& b : bottles) {
        auto* column = new QWidget;
        auto* v = new QVBoxLayout(column);
        auto* title = cardText(b.kind == "basic" ? tr("Basic Scent Bottle") : tr("Special Scent Bottle"), "color: #e8f0d8; font-weight: bold;", 1.5);
        title->setAlignment(Qt::AlignCenter);
        v->addWidget(title);
        nlohmann::json active = nlohmann::json::array();
        if (build_->contains("skills") && (*build_)["skills"].is_object() && (*build_)["skills"].value("active", nlohmann::json()).is_array())
            active = (*build_)["skills"]["active"];
        const bool hasSkill = b.slot - 1 < static_cast<int>(active.size()) && active[b.slot - 1].is_object() &&
                              !active[b.slot - 1].value("name", "").empty();
        const std::string skill = hasSkill ? active[b.slot - 1].value("name", "") : "";
        bool isElixir = true;   // a skill with no card is not judged
        if (hasSkill && skills_ && skills_->contains(skill)) {
            const nlohmann::json tags = (*skills_)[skill].value("tags", nlohmann::json::array());
            isElixir = std::ranges::find(tags, nlohmann::json("Elixir")) != tags.end();
        }
        auto* elixir = new QLabel;
        elixir->setAlignment(Qt::AlignCenter);
        QPixmap picture;
        if (hasSkill && skills_ && skills_->contains(skill)) picture = skillIcon(&(*skills_)[skill]);
        if (!picture.isNull()) elixir->setPixmap(picture.scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        elixir->setStyleSheet("background: transparent;");
        v->addWidget(elixir);
        elixir->setVisible(!picture.isNull());   // after it has a parent: shown before, it opened as its own window
        auto* name = cardText(hasSkill ? lang::skill(qs(skill)) : tr("No Elixir in active slot %1").arg(b.slot), "color: #f0f0e8;", 1.3);
        name->setAlignment(Qt::AlignCenter);
        v->addWidget(name);
        auto* ingredientRow = new QHBoxLayout;
        ingredientRow->addStretch();
        const nlohmann::json current = hasSkill ? active[b.slot - 1].value("ingredients", nlohmann::json::array()) : nlohmann::json::array();
        for (int k = 0; k < static_cast<int>(b.pickers.size()); ++k) {
            const QString have = k < static_cast<int>(current.size()) && current[k].is_string() ? qs(current[k].get<std::string>()) : QString();
            const QPixmap haveImage = have.isEmpty() ? QPixmap() : ingredientImage(have.toStdString());
            auto* button = new QPushButton(have.isEmpty() ? tr("+\nSelect\nIngredients") : haveImage.isNull() ? lang::name(have) : QString());
            button->setObjectName(QString("ingredient_%1_%2").arg(b.kind).arg(k));
            button->setFixedSize(116, 116);
            if (!haveImage.isNull()) {
                button->setIcon(QIcon(haveImage));
                button->setIconSize(QSize(106, 106));
            }
            button->setEnabled(hasSkill);
            button->setStyleSheet(QString("QPushButton { border: 3px solid %1; border-radius: 58px; background: qradialgradient(cx:0.5, "
                                          "cy:0.5, radius:0.6, fx:0.5, fy:0.5, stop:0 #2c4a24, stop:1 #142010); color: #eef6e4; "
                                          "font-weight: bold; } QPushButton:hover { border-color: #f2d070; }"
                                          "QPushButton:disabled { color: #6a7464; border-color: #3a4436; }")
                                      .arg(have.isEmpty() ? "#3e6a32" : "#8ad070"));
            button->setToolTip(have.isEmpty() ? tr("Pick an Ingredient") : ingredientText(have));
            // The pick rebuilds this page, so it waits until the menu has closed and this click has returned: the
            // button (and a menu parented to it) must not be deleted while they are still running.
            connect(button, &QPushButton::clicked, this, [this, b, k, button, ingredientText] {
                QMenu menu;
                QAction* none = menu.addAction(tr("(None)"));
                for (const QString& option : b.pickers[k]) {
                    QAction* a = menu.addAction(lang::name(option));
                    if (const QPixmap pm = ingredientImage(option.toStdString()); !pm.isNull()) a->setIcon(QIcon(pm));
                    a->setData(option);
                    a->setToolTip(ingredientText(option));
                }
                menu.setToolTipsVisible(true);
                const QAction* picked = menu.exec(button->mapToGlobal(QPoint(0, button->height())));
                if (!picked) return;
                const QString value = picked == none ? QString() : picked->data().toString();
                const QString kind = b.kind;
                QTimer::singleShot(0, this, [this, kind, k, value] { pickIngredient(kind, k, value); });
            });
            auto* cell = new QVBoxLayout;
            auto* kindLabel = cardText(lang::name(b.pickerKinds.value(k)), "color: #e8f0d8; font-weight: bold;");
            kindLabel->setAlignment(Qt::AlignHCenter | Qt::AlignBottom);
            kindLabel->setFixedWidth(190);   // as the effect's below: a long kind gets its second line
            cell->addWidget(kindLabel);
            cell->addWidget(button, 0, Qt::AlignHCenter);
            if (!haveImage.isNull()) {
                auto* haveName = cardText(lang::name(have), "color: #f0f0e8; font-weight: bold;");
                haveName->setAlignment(Qt::AlignHCenter);
                cell->addWidget(haveName, 0, Qt::AlignHCenter);
            }
            auto* effect = cardText(have.isEmpty() ? QString() : ingredientText(have), "color: #c8d8b8;");
            effect->setFixedWidth(190);
            effect->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
            cell->addWidget(effect, 0, Qt::AlignHCenter);
            cell->addStretch();
            ingredientRow->addLayout(cell);
        }
        ingredientRow->addStretch();
        v->addLayout(ingredientRow);
        auto* corresponds = cardText(b.slot == 2 ? tr("Corresponds to the second Active Skill slot") : tr("Corresponds to the third Active Skill slot"),
                                     "color: #c8d0b8;", 1.1);
        corresponds->setWordWrap(false);
        corresponds->setAlignment(Qt::AlignCenter);
        v->addWidget(corresponds);
        // Centred in their own width: an alignment given to the layout would cut a wrapped note to one line.
        const auto note = [v](const QString& text, const QString& style) {
            auto* l = cardText(text, style);
            l->setAlignment(Qt::AlignCenter);
            v->addWidget(l);
        };
        if (!hasSkill) note(tr("Put an Elixir Skill in active slot %1 on the Skills tab.").arg(b.slot), "color: #f0c060;");
        // What keeps the Ingredients from working (issue 67: both at once, and nothing said so).
        if (hasSkill && !isElixir)
            note(tr("%1 is not an Elixir Skill, so Ingredients do nothing here. Put an Elixir Skill in active slot %2 on the Skills tab.")
                     .arg(lang::skill(qs(skill)))
                     .arg(b.slot),
                 "color: #f0c060;");
        if (baseTraitOff())
            note(tr("The base trait is switched off, so Ingredients do nothing. Click it on the Hero Trait page to switch it back on."),
                 "color: #f0c060;");
        v->addStretch();
        row->addWidget(column);
    }
}
