#include "NetherrealmPage.h"

#include "EngineWords.h"
#include "GameImages.h"
#include "Lang.h"
#include "MobTable.h"
#include "NetherrealmPanel.h"
#include "Theme.h"
#include "VoidChartWindow.h"
#include "Wording.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSettings>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

using nlohmann::json;
using Kind = tob::MapLine::Kind;

namespace {

constexpr const char* kSetting = "netherrealm/map";
constexpr const char* kLearned = "netherrealm/modifiers";
constexpr const char* kLearnedDanger = "netherrealm/dangers";
// Every base affix the log has shown on this PC, "id|colour|Timemark|text", read or not: what the hand-kept list grows from
// (the game starts its log afresh each time it starts). Kept here only, never sent.
constexpr const char* kSeen = "netherrealm/seen";
constexpr const char* kFollow = "netherrealm/follow";
constexpr const char* kLogins = "netherrealm/logins";   // "2026.12.26-15.14.52|10626 30004 ..." each
constexpr int kDefaultTimemark = 9;   // TM8
constexpr int kKeyRole = Qt::UserRole + 1;   // a map's English name, which the settings keep
constexpr double kNoticeable = 0.005;  // a smaller change is left out of the short list

json readFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return json::object();
    json j = json::parse(file.readAll().toStdString(), nullptr, false);
    return j.is_object() ? j : json::object();
}

const json& listIn(const json& j, const char* key) {
    static const json none = json::array();
    const auto it = j.find(key);
    return it != j.end() && it->is_array() ? *it : none;
}

QString text(const json& j, const char* key) { return QString::fromStdString(j.value(key, std::string())); }

// An affix kept for a line the log has no text for.
constexpr const char* kUnread = QT_TRANSLATE_NOOP("NetherrealmPage", "An affix the app cannot read");

// An affix as it is shown: the game's own text where tlidb has the line, which few of a map's have.
QString shownAffix(const QString& english) { return wording::capital(english == kUnread ? NetherrealmPage::tr(kUnread) : lang::line(english)); }

// "TM8-1": the game writes it out in other languages.
QString shownTimemark(const QString& mark) {
    return lang::english() ? mark : lang::name(QString(mark).replace("TM", "Timemark "));
}

QString shortNumber(double v) {
    if (std::isinf(v)) return NetherrealmPage::tr("No limit");
    static const char* kSuffix[] = {"", "K", "M", "B", "T", "Qa", "Qi"};
    int i = 0;
    while (std::abs(v) >= 1000.0 && i < 6) {
        v /= 1000.0;
        ++i;
    }
    return QString::number(v, 'f', i == 0 ? 0 : 2) + kSuffix[i];
}

QString signedPercent(double change) {
    QString number = QString::number(change * 100.0, 'f', 1);
    if (number.endsWith(".0")) number.chop(2);
    if (number == "-0") number = "0";
    return (change > 0 ? "+" : "") + number + "%";
}

QString coloured(const QString& t, const QColor& c) { return "<span style='color:" + c.name() + "'>" + t.toHtmlEscaped() + "</span>"; }

// What lines do, in a few words: "-30% damage", "+10% monster Life".
QString effectOf(double damage, double toughness, double life) {
    QStringList parts;
    if (std::abs(damage) >= 5e-4) parts << NetherrealmPage::tr("%1 damage").arg(signedPercent(damage));
    if (std::abs(toughness) >= 5e-4) parts << NetherrealmPage::tr("%1 toughness").arg(signedPercent(toughness));
    if (std::abs(life - 1.0) >= 5e-4) parts << NetherrealmPage::tr("%1 monster Life").arg(signedPercent(life - 1.0));
    return parts.join("\n");
}

} // namespace

NetherrealmPage::NetherrealmPage(const tob::GameData& data, const QString& dataDir, QWidget* parent) : QWidget(parent), data_(data) {
    const QDir dir(QDir(dataDir).filePath("json"));
    maps_ = readFile(dir.filePath("netherrealm.json"));
    chart_ = std::make_unique<tob::VoidChart>(readFile(dir.filePath("void_chart.json")));
    listActivities();
    const json kept = readFile(dir.filePath("map_modifiers_owner.json"));
    for (const json& m : listIn(kept, "modifiers")) known_.push_back({text(m, "text"), m.value("danger", 0)});
    const QStringList dangerous = QSettings().value(kLearnedDanger).toStringList();
    for (const QString& t : QSettings().value(kLearned).toStringList())
        if (std::ranges::none_of(known_, [&](const Affix& a) { return a.text == t; })) known_.push_back({t, dangerous.contains("2|" + t) ? 2 : dangerous.contains("1|" + t) ? 1 : 0});

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(scroll);
    auto* body = new QWidget;
    scroll->setWidget(body);
    auto* layout = new QVBoxLayout(body);
    layout->setSpacing(theme::kSpace);

    auto* where = new QHBoxLayout;
    timemark_ = new QComboBox;
    timemark_->setObjectName("netherrealmTimemark");
    where->addWidget(timemark_);
    map_ = new QComboBox;
    map_->setObjectName("netherrealmMap");
    map_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    map_->setMinimumContentsLength(12);
    where->addWidget(map_, 1);
    level_ = new QLabel;
    level_->setObjectName("netherrealmLevel");
    level_->setToolTip(tr("The monsters' level: it sets how much your Armor and Evasion do"));
    where->addWidget(level_);
    layout->addLayout(where);
    auto* source = new QHBoxLayout;
    follow_ = new QCheckBox(tr("Follow my game"));
    follow_->setObjectName("netherrealmFollow");
    follow_->setToolTip(tr("Take the map from the game's log each time you enter one.\nChanging the map here by hand turns it off."));
    source->addWidget(follow_);
    status_ = new QLabel;
    status_->setObjectName("netherrealmStatus");
    status_->setWordWrap(true);
    status_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    source->addWidget(status_, 1);
    layout->addLayout(source);

    auto* headline = new QHBoxLayout;
    headline->setSpacing(theme::kSpace);
    for (QLabel*& tile : headline_) {
        tile = new QLabel;
        tile->setTextFormat(Qt::RichText);
        tile->setAlignment(Qt::AlignCenter);
        headline->addWidget(tile, 1);
    }
    layout->addLayout(headline);
    layout->addWidget(mapPanel());
    mobTable_ = new MobTable;
    connect(mobTable_->addButton(), &QPushButton::clicked, this, &NetherrealmPage::pickActivity);
    connect(mobTable_, &MobTable::removed, this, [this](const QString& activity) {
        added_.removeAll(activity);
        changed(false);
    });
    layout->addWidget(mobTable_);

    table_ = new QTableWidget(0, 4);
    table_->setObjectName("netherrealmTable");
    table_->setHorizontalHeaderLabels({tr("What changes"), tr("In town"), tr("On the map"), ""});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table_->horizontalHeaderItem(0)->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    for (int c : {1, 2}) table_->horizontalHeaderItem(c)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    table_->verticalHeader()->setVisible(false);
    table_->setShowGrid(false);
    table_->setFrameShape(QFrame::NoFrame);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionMode(QAbstractItemView::NoSelection);
    table_->setFocusPolicy(Qt::NoFocus);
    table_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);   // the page scrolls
    layout->addWidget(table_);
    auto* foot = new QHBoxLayout;
    note_ = new QLabel;
    note_->setWordWrap(true);
    foot->addWidget(note_, 1);
    all_ = new QPushButton;
    all_->setObjectName("netherrealmAll");
    foot->addWidget(all_, 0, Qt::AlignTop);
    layout->addLayout(foot);
    layout->addStretch(1);

    timer_ = new QTimer(this);
    timer_->setSingleShot(true);
    timer_->setInterval(120);
    connect(timer_, &QTimer::timeout, this, &NetherrealmPage::calculate);

    for (const json& t : listIn(maps_, "timemarks")) {
        const QString mark = QString::fromStdString(t.get<std::string>());
        timemark_->addItem(shownTimemark(mark), mark);
    }
    timemark_->setCurrentIndex(std::min(kDefaultTimemark, timemark_->count() - 1));
    map_->addItem(tr("Any map"));
    for (const json& plane : listIn(maps_, "planes"))
        for (const json& m : listIn(plane, "maps")) {
            map_->addItem(tr("%1: %2").arg(lang::name(text(plane, "name")), lang::name(text(m, "name"))), QString::fromStdString(m.value("levels", json::array()).dump()));
            map_->setItemData(map_->count() - 1, text(plane, "name") + ": " + text(m, "name"), kKeyRole);
        }
    restore();
    fitProbe();
    follow_->setChecked(QSettings().value(kFollow, true).toBool());

    connect(follow_, &QCheckBox::toggled, this, [this](bool on) {
        QSettings().setValue(kFollow, on);
        if (on) takeGameMap();
        showStatus();
    });
    connect(timemark_, &QComboBox::currentIndexChanged, this, [this] { changed(true); });
    connect(map_, &QComboBox::currentIndexChanged, this, [this] { changed(true); });
    connect(all_, &QPushButton::clicked, this, [this] {
        showAll_ = !showAll_;
        showReport();
    });
    theme::onChange(this, [this] { restyle(); });
    restyle();
}

// As the game's: the title bar, a diamond a line, the slots beside it, two buttons below.
QWidget* NetherrealmPage::mapPanel() {
    panel_ = new QFrame;
    panel_->setObjectName("netherrealmPanel");
    auto* columns = new QHBoxLayout(panel_);
    columns->setContentsMargins(10, 10, 10, 10);
    columns->setSpacing(10);
    auto* left = new QVBoxLayout;
    left->setSpacing(6);
    title_ = new QLabel(tr("Base Affix"));
    left->addWidget(title_);
    list_ = new QVBoxLayout;
    list_->setSpacing(2);
    left->addLayout(list_);
    none_ = new QLabel(tr("No affixes on this map"));
    none_->setContentsMargins(8, 4, 0, 4);
    left->addWidget(none_);
    left->addStretch(1);
    auto* buttons = new QHBoxLayout;
    add_ = new QPushButton(tr("Add affix"));
    add_->setObjectName("netherrealmAdd");
    connect(add_, &QPushButton::clicked, this, &NetherrealmPage::pickAffix);
    buttons->addWidget(add_, 1);
    auto* clear = new QPushButton(tr("Clear map"));
    clear->setObjectName("netherrealmClear");
    clear->setToolTip(tr("Take every affix, Compass and Probe off"));
    connect(clear, &QPushButton::clicked, this, [this] {
        affixes_.clear();
        slots_.fill({});
        added_.clear();
        logActivities_.reset();
        changed(true);
    });
    buttons->addWidget(clear, 1);
    left->addLayout(buttons);
    chartButton_ = new QPushButton;
    chartButton_->setObjectName("netherrealmChart");
    connect(chartButton_, &QPushButton::clicked, this, [this] { openChart(); });
    left->addWidget(chartButton_);
    columns->addLayout(left, 1);

    auto* slotColumn = new QVBoxLayout;
    slotColumn->setSpacing(6);
    for (int i = 0; i < kSlots; ++i) {
        if (i == kFirstCompass) {
            auto* rule = new QFrame;
            rule->setObjectName("netherrealmRule");
            rule->setFixedHeight(1);
            slotColumn->addWidget(rule);
        }
        tiles_[i] = new SlotTile(i == kProbe ? tr("Probe") : i == kSeason ? tr("Season Compass") : tr("Compass"));
        if (i == kSeason) tiles_[i]->setLocked(tr("The season's Compass: locked this season"));
        connect(tiles_[i], &QAbstractButton::clicked, this, [this, i] { pickItem(i); });
        connect(tiles_[i], &SlotTile::emptied, this, [this, i] { setSlot(i, {}); });
        slotColumn->addWidget(tiles_[i]);
    }
    slotColumn->addStretch(1);
    columns->addLayout(slotColumn);
    return panel_;
}

void NetherrealmPage::restyle() {
    const theme::Tokens& t = theme::current();
    panel_->setStyleSheet(theme::cardFrame("#netherrealmPanel") + "#netherrealmRule { background: " + theme::css(t.cardRule) + "; border: none; }");
    title_->setStyleSheet("color: " + theme::css(t.cardHeading) + "; background: " + theme::css(t.cardRule, 90) +
                          "; font-weight: bold; padding: 5px 8px; border-radius: " + QString::number(theme::radiusSmall()) + "px;");
    showMobs();
    showChart();
    none_->setStyleSheet("color: " + theme::css(t.cardMuted) + "; background: transparent;");
    for (QLabel* tile : headline_)
        tile->setStyleSheet("QLabel { background: " + theme::css(t.panel) + "; border: 1px solid " + theme::css(t.border) + "; border-radius: " +
                            QString::number(theme::radius()) + "px; padding: 6px 4px; }");
    for (QLabel* l : {status_, note_, level_}) l->setStyleSheet("color: " + theme::css(t.muted) + ";");
    showMap();
    showReport();
    showStatus();
}

const json* NetherrealmPage::item(const QString& name) const {
    for (const json& i : listIn(maps_, "items"))
        if (text(i, "name") == name) return &i;
    return nullptr;
}

// Its lines about a fight: its drops change nothing here.
std::vector<std::string> NetherrealmPage::fightLines(const json& i) const {
    std::vector<std::string> out;
    for (const json& l : listIn(i, "lines"))
        if (const auto line = l.get<std::string>(); tob::readMapLine(line).kind != Kind::NoEffect) out.push_back(line);
    return out;
}

void NetherrealmPage::pickItem(int slot) {
    const std::string kind = slot == kProbe ? "Probe" : "Compass";
    std::vector<PickPopup::Entry> entries;
    for (const json& i : listIn(maps_, "items")) {
        if (i.value("kind", "") != kind) continue;
        QStringList lines;
        for (const std::string& l : fightLines(i)) lines << lang::line(QString::fromStdString(l)).remove("In Netherrealm stages, ");
        if (lines.isEmpty()) continue;
        for (QString& l : lines) l = wording::capital(l);
        entries.push_back({lang::name(text(i, "name")), lines.join("\n"), QIcon(mapItemImage(i.value("image", ""))), !fits(slot, i), text(i, "name")});
    }
    std::ranges::stable_partition(entries, [](const PickPopup::Entry& e) { return !e.blocked; });
    auto* popup = new PickPopup(kind == "Probe" ? tr("Search Probes") : tr("Search Compasses"), entries, false,
                                [this, slot](const QString& name) { setSlot(slot, name); }, this);
    popup->openAt(tiles_[slot]);
}

void NetherrealmPage::pickAffix() {
    std::vector<PickPopup::Entry> entries;
    for (const Affix& a : known_) entries.push_back({lang::line(a.text), {}, {}, false, a.text});
    auto* popup = new PickPopup(tr("Search or type an affix"), entries, true, [this](const QString& t) { addAffix(t); }, this);
    popup->openAt(add_);
}

void NetherrealmPage::addAffix(const QString& typed) {
    const auto known = std::ranges::find_if(known_, [&](const Affix& a) { return a.text.compare(typed, Qt::CaseInsensitive) == 0 || lang::line(a.text) == typed; });
    affixes_.push_back(known != known_.end() ? *known : Affix{typed});
    changed(true);
}

// Profound Probes go into Profound maps and Deep Space ones into Deep Space; TM8 and below take none (owner, 2026-12-25).
QString NetherrealmPage::probesHere() const {
    const QString mark = timemark_->currentData().toString();
    return mark.startsWith("Profound") ? "Profound" : mark == "Deep Space" ? mark : QString();
}

void NetherrealmPage::fitProbe() {
    tiles_[kProbe]->setLocked(probesHere().isEmpty() ? tr("Probes only go into Profound and Deep Space maps") : QString());
    if (const json* i = item(slots_[kProbe]); i && !fits(kProbe, *i)) slots_[kProbe].clear();
}

// The game's rules (owner, 2026-12-25): no Compass twice, and one Compass of an activity (Bounty Outlaw or Alert Outlaw);
// general ones go together (Sinful Plunder with its Artifact), and so do the gods' trials, whose activities differ.
bool NetherrealmPage::fits(int slot, const json& i) const {
    if (slot == kSeason || i.value("kind", "") != (slot == kProbe ? "Probe" : "Compass")) return false;
    if (slot == kProbe) {
        const QString here = probesHere();
        return !here.isEmpty() && text(i, "name").contains(here);
    }
    const std::string activity = i.value("activity", "");
    for (int s = kFirstCompass; s < kSlots; ++s) {
        const json* other = s == slot || slots_[s].isEmpty() ? nullptr : item(slots_[s]);
        if (!other) continue;
        if (slots_[s] == text(i, "name") || (!activity.empty() && other->value("activity", "") == activity)) return false;
    }
    return true;
}

void NetherrealmPage::setSlot(int slot, const QString& name) {
    const json* i = item(name);
    if (i && !fits(slot, *i)) return;
    slots_[slot] = i ? name : QString();
    changed(true);
}

int NetherrealmPage::level() const {
    if (follow_->isChecked() && game_ && game_->level > 0) return game_->level;   // the game's own
    const int mark = std::max(0, timemark_->currentIndex());
    const json levels = json::parse(map_->currentData().toString().toStdString(), nullptr, false);
    if (levels.is_array() && mark < static_cast<int>(levels.size()) && levels[mark].get<int>() > 0) return levels[mark];
    // Any map, or one that is not there at this Timemark: the first map that is.
    for (const json& plane : listIn(maps_, "planes"))
        for (const json& m : listIn(plane, "maps"))
            if (const json& l = listIn(m, "levels"); mark < static_cast<int>(l.size()) && l[mark].get<int>() > 0) return l[mark];
    return 0;
}

void NetherrealmPage::changed(bool byHand) {
    if (filling_) return;
    fitProbe();
    if (byHand && follow_->isChecked()) follow_->setChecked(false);
    save();
    stale_ = true;
    report_ = {};
    showMap();
    showChart();
    showStatus();
    if (isVisible()) timer_->start();
}

void NetherrealmPage::setBuild(const json& build) {
    build_ = build;
    stale_ = true;
    if (isVisible()) timer_->start();
}

void NetherrealmPage::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    showStatus();
    if (stale_) timer_->start(0);
}

void NetherrealmPage::mapEntered(const gamelog::MapEntry& map, bool still) {
    const bool left = game_ && !still;
    game_ = map;
    still_ = still;
    learn(map);
    if (follow_->isChecked() && (!left || affixes_.empty())) takeGameMap();
    showStatus();
}

// Each login names a part of the Void Chart: the last ones are kept, the newest first, since the game soon drops its older logs.
void NetherrealmPage::loginsRead(const std::vector<gamelog::ChartLogin>& logins) {
    constexpr qsizetype kKept = 40;
    QSettings settings;
    const QStringList before = settings.value(kLogins).toStringList();
    QStringList kept = before;
    for (const gamelog::ChartLogin& l : logins) {
        QStringList ids;
        for (int id : l.nodes) ids << QString::number(id);
        if (!ids.isEmpty()) kept << QString::fromStdString(l.time) + '|' + ids.join(' ');
    }
    kept.sort();   // by time
    kept.removeDuplicates();
    std::ranges::reverse(kept);
    kept = kept.mid(0, kKept);
    if (kept == before) return;
    settings.setValue(kLogins, kept);
    if (follow_->isChecked() && game_) takeGameMap();
}

// Base affixes the list lacks are kept for picking later.
void NetherrealmPage::learn(const gamelog::MapEntry& map) {
    QSettings settings;
    QStringList learned = settings.value(kLearned).toStringList(), dangerous = settings.value(kLearnedDanger).toStringList();
    QStringList seen = settings.value(kSeen).toStringList();
    const qsizetype before = learned.size(), seenBefore = seen.size();
    for (const auto& m : map.modifiers) {
        if (const QString one = QString("%1|%2|%3|").arg(m.id).arg(m.danger).arg(map.timemark) + QString::fromStdString(m.text); m.base() && !seen.contains(one))
            seen << one;
        const Kind kind = tob::readMapLine(m.text).kind;
        const QString line = QString::fromStdString(m.text);
        if (!m.base() || kind == Kind::NoEffect || kind == Kind::Unreadable ||
            std::ranges::any_of(known_, [&](const Affix& a) { return a.text == line; }))
            continue;
        known_.push_back({line, m.danger});
        learned << line;
        if (m.danger) dangerous << QString("%1|%2").arg(m.danger).arg(line);
    }
    if (seen.size() != seenBefore) settings.setValue(kSeen, seen);
    if (learned.size() == before) return;
    settings.setValue(kLearned, learned);
    settings.setValue(kLearnedDanger, dangerous);
}

// The log lists lines, not items: a Compass or Probe is on the map when all its lines are there (a longer one first, and
// each line taken once). Lines left over that are about a fight join the affixes.
void NetherrealmPage::takeGameMap() {
    if (!game_) return;
    filling_ = true;
    if (game_->timemark >= 0 && game_->timemark < timemark_->count()) timemark_->setCurrentIndex(game_->timemark);
    map_->setCurrentIndex(0);   // the log names the plane, not the map
    affixes_.clear();
    slots_.fill({});
    std::vector<gamelog::MapEntry::Modifier> others;
    for (const auto& m : game_->modifiers) {
        const Kind kind = tob::readMapLine(m.text).kind;
        if (!m.base()) others.push_back(m);
        else if (kind == Kind::Unreadable) affixes_.push_back({kUnread, m.danger});
        else affixes_.push_back({QString::fromStdString(m.text), m.danger});   // drops too, as the game lists them
    }
    std::ranges::reverse(affixes_);   // the game lists them from the last (owner's screenshot)
    std::vector<const json*> items;
    for (const json& i : listIn(maps_, "items"))
        if (i.value("kind", "") != "Season Compass" && !fightLines(i).empty()) items.push_back(&i);
    std::ranges::stable_sort(items, [](const json* a, const json* b) { return listIn(*a, "lines").size() > listIn(*b, "lines").size(); });
    for (const json* i : items) {
        const bool probe = i->value("kind", "") == "Probe";
        const int first = probe ? kProbe : kFirstCompass, end = probe ? kProbe + 1 : kSlots;
        std::vector<gamelog::MapEntry::Modifier> rest = others;
        const bool all = std::ranges::all_of(listIn(*i, "lines"), [&](const json& l) {
            const auto at = std::ranges::find(rest, l.get<std::string>(), &gamelog::MapEntry::Modifier::text);
            if (at == rest.end()) return false;
            rest.erase(at);
            return true;
        });
        const auto slot = std::find(slots_.begin() + first, slots_.begin() + end, QString());
        if (!all || slot == slots_.begin() + end || !fits(static_cast<int>(slot - slots_.begin()), *i)) continue;
        *slot = text(*i, "name");
        others = std::move(rest);
    }
    readChart(others);
    for (const auto& m : others)
        if (const Kind kind = tob::readMapLine(m.text).kind; kind == Kind::Counted || kind == Kind::NotCounted)
            affixes_.push_back({QString::fromStdString(m.text), m.danger});
    filling_ = false;
    changed(false);
}

void NetherrealmPage::showStatus() {
    level_->setText(level() > 0 ? tr("Lv. %1").arg(level()) : QString());
    if (!follow_->isChecked()) return status_->setText(tr("Set by hand"));
    if (const QString off = logState ? logState() : QString(); !off.isEmpty()) return status_->setText(off);
    if (!game_) return status_->setText(tr("Waiting for you to enter a map"));
    QString plane = tr("Netherrealm");
    for (const json& p : listIn(maps_, "planes"))
        if (p.value("game_id", 0) == game_->plane) plane = lang::name(text(p, "name"));
    status_->setText((still_ ? tr("On the map: %1") : tr("Your last map: %1")).arg(plane));
}

void NetherrealmPage::showMap() {
    const auto rowsNow = affixes_.size();
    qDeleteAll(affixRows_);   // at once: a later delete leaves them in the list meanwhile
    affixRows_.clear();
    const bool worked = !report_.rows.empty() || (!stale_ && rowsNow == 0);
    auto rowAt = [&](int at) { return worked && at >= 0 && at < static_cast<int>(report_.rows.size()) ? &report_.rows[at] : nullptr; };
    const int firstAffix = slotRows_.empty() ? 0 : slotRows_.back();
    for (std::size_t i = 0; i < rowsNow; ++i) {
        auto* row = new AffixRow(shownAffix(affixes_[i].text), affixes_[i].danger);
        const tob::MapLine line = tob::readMapLine(affixes_[i].text.toStdString());
        const auto* share = rowAt(firstAffix + static_cast<int>(i));
        QString effect;
        if (line.mobs) effect = tr("By monster");
        else if (line.kind == Kind::NotCounted || line.kind == Kind::Unreadable) effect = tr("Not counted");
        else if (line.kind == Kind::Counted && share) {
            effect = effectOf(share->damage, share->toughness, line.lifeFactor * (1.0 + line.extraLife));
            const bool better = share->damage + share->toughness > 0;
            effect = effect.isEmpty() ? (!line.ailments.empty() && share->line.lines.empty() ? tr("Immune") : share->other ? tr("Changes below") : tr("No change")) : coloured(effect, better ? panelGain() : panelLoss()).replace("\n", "<br>");
        }
        if (line.elites && share && (line.ailments.empty() || !share->line.lines.empty())) effect += "<br><small>" + tr("Against Elites") + "</small>";
        row->setEffect(effect, line.kind != Kind::Counted, enginewords::shown(QString::fromStdString(share ? share->line.note : line.note)));
        connect(row, &AffixRow::removed, this, [this, i] {
            QTimer::singleShot(0, this, [this, i] {   // after the click: the row is made again
                if (i < affixes_.size()) affixes_.erase(affixes_.begin() + static_cast<std::ptrdiff_t>(i));
                changed(true);
            });
        });
        list_->addWidget(row);
        affixRows_.push_back(row);
    }
    none_->setVisible(affixes_.empty());

    for (std::size_t s = 0; s < slots_.size(); ++s) {
        const json* i = slots_[s].isEmpty() ? nullptr : item(slots_[s]);
        if (!i) {
            if (tiles_[s]->isEnabled()) tiles_[s]->setEmpty();   // a locked one says why
            continue;
        }
        double damage = 1.0, life = 1.0;
        QStringList lines;
        const std::vector<std::string> fight = fightLines(*i);
        for (std::size_t l = 0; l < fight.size(); ++l) {
            const tob::MapLine line = tob::readMapLine(fight[l]);
            life *= line.lifeFactor * (1.0 + line.extraLife);
            const auto* share = s < slotRows_.size() ? rowAt(slotRows_[s] + static_cast<int>(l)) : nullptr;
            damage *= share ? 1.0 + share->damage : line.damageFactor;
        }
        for (const json& l : listIn(*i, "lines")) lines << lang::line(QString::fromStdString(l.get<std::string>()));
        // A tile has room for one: the damage, else the monsters' Life.
        const QString effect = std::abs(damage - 1.0) >= 5e-4 ? signedPercent(damage - 1.0)
                               : std::abs(life - 1.0) >= 5e-4 ? tr("Life %1").arg(signedPercent(life - 1.0))
                                                              : QString();
        tiles_[s]->setItem(lang::name(slots_[s]), mapItemImage(i->value("image", "")), effect, lang::name(slots_[s]) + "\n" + lines.join("\n"));
    }
}

void NetherrealmPage::calculate() {
    timer_->stop();
    if (!stale_ || !build_.is_object()) return;
    stale_ = false;
    tob::MapSetup setup{level(), {}};
    slotRows_.clear();
    for (const QString& name : slots_) {
        slotRows_.push_back(static_cast<int>(setup.lines.size()));
        if (const json* i = name.isEmpty() ? nullptr : item(name))
            for (std::string& l : fightLines(*i)) setup.lines.push_back(std::move(l));
    }
    slotRows_.push_back(static_cast<int>(setup.lines.size()));
    for (const Affix& a : affixes_) setup.lines.push_back(a.text.toStdString());
    for (std::string& l : chartLines()) setup.lines.push_back(std::move(l));   // after them: slotRows_ ends with the affixes' first
    for (const QString& a : activityKeys()) setup.activities.push_back(a.toStdString());
    try {
        report_ = tob::netherrealmReport(data_, build_, setup);
    } catch (const std::exception& e) {
        report_ = {};
        table_->setRowCount(0);
        mobTable_->clear();
        note_->setText(tr("Calculation failed: %1").arg(e.what()));
        return;
    }
    showMap();
    showMobs();
    showReport();
}

void NetherrealmPage::showReport() {
    const theme::Tokens& t = theme::current();
    table_->setRowCount(0);
    int hidden = 0;
    // `better` +1 when more is better, -1 when less is, 0 neither.
    auto row = [&](const QString& name, const QString& town, const QString& map, const QString& change, double by, int better, const QString& tip = {}) {
        const int r = table_->rowCount();
        table_->insertRow(r);
        const QString texts[] = {name, town, map, change};
        const bool same = std::abs(by) < kNoticeable;
        for (int c = 0; c < 4; ++c) {
            auto* cell = new QTableWidgetItem(texts[c]);
            if (c > 0) cell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            cell->setToolTip(tip);
            if (c == 3) cell->setForeground(same || better == 0 ? t.muted : by * better > 0 ? t.gain : t.loss);
            table_->setItem(r, c, cell);
        }
        table_->item(r, 0)->setData(Qt::UserRole, same);
        hidden += same;
        table_->setRowHidden(r, same && !showAll_);
    };
    auto amount = [&](const QString& name, double town, double map, const QString& tip = {}) {
        const double by = std::isinf(town) || !(town > 0.0) ? 0.0 : map / town - 1.0;
        row(name, shortNumber(town), shortNumber(map), signedPercent(by), by, 1, tip);
        return by;
    };
    auto points = [&](const QString& name, double town, double map, int better = 1) {   // percentages: the difference
        const double by = map - town;
        row(name, QString::number(town, 'f', 1) + "%", QString::number(map, 'f', 1) + "%", QString("%1%2").arg(by > 0 ? "+" : "").arg(by, 0, 'f', 1),
            by / 100.0, better);
    };
    const tob::MapSide &town = report_.town, &map = report_.map;
    const tob::Defences &a = town.defences, &b = map.defences;
    const double dps = town.dps > 0.0 ? map.dps / town.dps - 1.0 : 0.0;
    double worst = 0.0;
    QString worstOf;
    if (!stale_) {
        if (town.uncappedDps > town.dps * 1.0005 || map.uncappedDps > map.dps * 1.0005) {
            amount(tr("DPS without the damage cap"), town.uncappedDps, map.uncappedDps);
            points(tr("Time at the damage cap"), town.cappedWindows * 100.0, map.cappedWindows * 100.0, 0);
        }
        using E = tob::Defences;
        const std::pair<const char*, E::TypeEhp E::*> kTypes[] = {{QT_TR_NOOP("Physical"), &E::physicalEhp}, {QT_TR_NOOP("Fire"), &E::fireEhp}, {QT_TR_NOOP("Cold"), &E::coldEhp},
                                                                  {QT_TR_NOOP("Lightning"), &E::lightningEhp}, {QT_TR_NOOP("Erosion"), &E::erosionEhp}};
        // One row when the map changes every type alike, with the weakest type's numbers.
        auto types = [&](const QString& together, const QString& each, double E::TypeEhp::*what) {
            double low = 1e300, high = -1e300;
            const std::pair<const char*, E::TypeEhp E::*>* weakest = nullptr;
            for (const auto& type : kTypes) {
                const double x = (a.*type.second).*what, y = (b.*type.second).*what;
                if (!(x > 0.0) || std::isinf(x)) continue;
                const double by = y / x - 1.0;
                low = std::min(low, by);
                high = std::max(high, by);
                if (!weakest || y < (b.*weakest->second).*what) weakest = &type;
                if (by < worst - 1e-9) {
                    worst = by;
                    worstOf = together;
                }
            }
            if (weakest && high - low < 5e-4 && !showAll_)
                amount(together, (a.*weakest->second).*what, (b.*weakest->second).*what, tr("The same for every damage type. Shown: %1, your weakest.").arg(tr(weakest->first)));
            else
                for (const auto& type : kTypes) amount(each.arg(tr(type.first)), (a.*type.second).*what, (b.*type.second).*what);
        };
        types(tr("Max hit"), tr("Max %1 hit"), &E::TypeEhp::maxHit);
        if (std::abs(a.enemyCritChance - b.enemyCritChance) > 1e-9 || std::abs(a.enemyCritMultiplier - b.enemyCritMultiplier) > 1e-9) {
            types(tr("Average hit with crits"), tr("Average %1 hit with crits"), &E::TypeEhp::averageHit);
            points(tr("Monsters' Critical Strike Chance"), a.enemyCritChance * 100.0, b.enemyCritChance * 100.0, -1);
            points(tr("Damage of their Critical Strikes"), a.enemyCritMultiplier * 100.0, b.enemyCritMultiplier * 100.0, -1);
        }
        types(tr("Damage over time survived"), tr("%1 damage over time survived"), &E::TypeEhp::dotEhp);
        amount(tr("Max Life"), a.maxLife, b.maxLife);
        amount(tr("Max Energy Shield"), a.maxEnergyShield, b.maxEnergyShield);
        amount(tr("Barrier Shield"), a.barrierShield, b.barrierShield);
        if (a.barrierAbsorption > 0.0 || b.barrierAbsorption > 0.0) points(tr("Barrier Absorption Rate"), a.barrierAbsorption * 100.0, b.barrierAbsorption * 100.0);
        points(tr("Armor damage reduction"), a.armorReduction * 100.0, b.armorReduction * 100.0);
        points(tr("Evade chance (attacks)"), a.evadeChance * 100.0, b.evadeChance * 100.0);
        points(tr("Evade chance (spells)"), a.spellEvadeChance * 100.0, b.spellEvadeChance * 100.0);
        points(tr("Attack Block Chance"), a.attackBlock, b.attackBlock);
        points(tr("Spell Block Chance"), a.spellBlock, b.spellBlock);
        points(tr("Fire Resistance"), a.fire.effective, b.fire.effective);
        points(tr("Cold Resistance"), a.cold.effective, b.cold.effective);
        points(tr("Lightning Resistance"), a.lightning.effective, b.lightning.effective);
        points(tr("Erosion Resistance"), a.erosion.effective, b.erosion.effective);
        points(tr("Life Regain"), a.lifeRegain, b.lifeRegain);
        points(tr("Energy Shield Regain"), a.shieldRegain, b.shieldRegain);
        auto seconds = [&](const QString& name, double was, double is) {   // longer is worse
            const double by = was > 0.0 ? is / was - 1.0 : 0.0;
            row(name, tr("%1 s").arg(was, 0, 'f', 2), tr("%1 s").arg(is, 0, 'f', 2), signedPercent(by), by, -1);
        };
        // An interval matters only with some Regain.
        if (a.lifeRegain > 0.0 || b.lifeRegain > 0.0) seconds(tr("Life Regain Interval"), a.lifeRegainInterval, b.lifeRegainInterval);
        if (a.shieldRegain > 0.0 || b.shieldRegain > 0.0) seconds(tr("Energy Shield Regain Interval"), a.shieldRegainInterval, b.shieldRegainInterval);
        amount(tr("Life Regeneration per second"), a.lifeRegenPerSecond, b.lifeRegenPerSecond);
        points(tr("Mana Regeneration Speed"), a.manaRegenSpeedMultiplier * 100.0, b.manaRegenSpeedMultiplier * 100.0);
        if (a.maxEnergyShield > 0.0 || b.maxEnergyShield > 0.0) {   // against the game's own 20% a second, 2 s after a hit
            points(tr("Energy Shield Charge Speed"), a.energyShieldChargeSpeedMultiplier * 100.0, b.energyShieldChargeSpeedMultiplier * 100.0);
            points(tr("Energy Shield Charge Interval"), a.energyShieldChargeIntervalMultiplier * 100.0, b.energyShieldChargeIntervalMultiplier * 100.0, -1);
        }
    }
    // The table is as tall as its rows, and gone while it has none to show.
    const bool rowsShown = showAll_ || table_->rowCount() > hidden;
    int height = table_->horizontalHeader()->sizeHint().height() + 2;
    for (int r = 0; r < table_->rowCount(); ++r)
        if (!table_->isRowHidden(r)) height += table_->rowHeight(r);
    table_->setFixedHeight(height);
    table_->setVisible(rowsShown);

    auto tile = [&](int i, const QString& name, const QString& value, const QString& change, double by, int better, const QString& tip) {
        const QColor c = std::abs(by) < 5e-4 ? t.muted : by * better > 0 ? t.gain : t.loss;
        headline_[i]->setText("<div style='color:" + t.muted.name() + "'>" + name + "</div><div style='font-size:15pt; color:" + t.textStrong.name() + "'>" +
                              value + "</div><div>" + coloured(change, c) + "</div>");
        headline_[i]->setToolTip(tip);
    };
    const bool none = stale_ || !(town.dps > 0.0);
    const QString blank(QChar(0x2013));
    tile(0, tr("DPS"), none ? blank : shortNumber(map.dps), none ? tr("No main skill") : signedPercent(dps), none ? 0.0 : dps, 1,
         tr("Full DPS on the map, with the game's damage cap: 3T for all your skills together in every 6 frames (15T a second),\n"
         "damage landing once a frame and at most 30 uses a second.") +
             (none ? QString() : "\n" + tr("In town: %1").arg(shortNumber(town.dps))));
    const bool never = std::isinf(report_.killTime);
    tile(1, tr("Kill time"), none ? blank : never ? tr("Never") : "x" + QString::number(report_.killTime, 'f', 2),
         none || never ? blank : signedPercent(report_.killTime - 1.0), none || never ? 0.0 : report_.killTime - 1.0, -1,
         tr("How many times as long the same monster takes to kill, from your DPS and the monsters' extra Life.\n"
         "Their Life itself is not known, so there are no seconds."));
    tile(2, tr("Toughness"), stale_ ? blank : signedPercent(worst), stale_ || worstOf.isEmpty() ? tr("No loss") : worstOf, worst, 1,
         tr("The biggest drop in the hit or the damage over time you survive"));

    QStringList missing;
    for (const Affix& x : affixes_)
        if (const tob::MapLine line = tob::readMapLine(x.text.toStdString()); !line.mobs && (line.kind == Kind::NotCounted || line.kind == Kind::Unreadable)) missing << shownAffix(x.text);
    note_->setText(!missing.isEmpty() ? tr("%1 of %2 affixes not counted").arg(missing.size()).arg(affixes_.size())
                   : !stale_ && !rowsShown ? tr("Nothing else changes on this map")
                                           : QString());
    note_->setToolTip(missing.join("\n"));
    all_->setText(showAll_ ? tr("Show only changes") : tr("Show all stats"));
    all_->setVisible(!stale_);
}

void NetherrealmPage::listActivities() {
    for (const auto& c : chart_->constellations()) {
        if (c.activity.empty()) continue;
        Activity a{c.activity, c.name, {}};
        for (const json& i : listIn(maps_, "items"))
            if (i.value("activity", "") == c.activity && !listIn(i, "lines").empty() && a.present.empty()) a.present = listIn(i, "lines")[0].get<std::string>();
        activities_.push_back(std::move(a));
    }
    activities_.push_back({"Tartarus", {}, "There are Tartarus Fugitive Inmates in this stage"});   // the season's: no constellation
}

QString NetherrealmPage::activityName(const std::string& key) const {
    const auto a = std::ranges::find(activities_, key, &Activity::key);
    return a == activities_.end() || a->constellation.empty() ? tr("Tartarus") : constellationName(a->constellation);   // the only one without
}

QStringList NetherrealmPage::activityKeys() const {
    QStringList on = added_;
    if (logActivities_) on += *logActivities_;
    else
        for (const auto& c : chart_->constellations())
            if (!c.activity.empty() && std::ranges::any_of(c.nodes, [&](int id) { return active_.contains(id); })) on << QString::fromStdString(c.activity);
    for (const QString& s : slots_)
        if (const json* i = s.isEmpty() ? nullptr : item(s)) on << text(*i, "activity");
    QStringList out;
    for (const Activity& a : activities_)
        if (on.contains(QString::fromStdString(a.key))) out << QString::fromStdString(a.key);
    return out;
}

void NetherrealmPage::addActivity(const QString& activity) {
    if (activityKeys().contains(activity) || std::ranges::none_of(activities_, [&](const Activity& a) { return activity == QString::fromStdString(a.key); })) return;
    added_ << activity;
    changed(false);   // a row more, the same map: the game is still followed
}

void NetherrealmPage::pickActivity() {
    std::vector<PickPopup::Entry> entries;
    const QStringList on = activityKeys();
    for (const Activity& a : activities_) {
        QIcon icon;
        for (const auto& c : chart_->constellations())
            if (c.name == a.constellation) icon = QIcon(mapItemImage(chart_->node(c.start)->image));
        const QString key = QString::fromStdString(a.key);
        entries.push_back({activityName(a.key), {}, icon, on.contains(key), key});
    }
    std::ranges::stable_partition(entries, [](const PickPopup::Entry& e) { return !e.blocked; });
    auto* popup = new PickPopup(tr("Search activities"), entries, false, [this](const QString& key) { addActivity(key); }, this);
    popup->openAt(mobTable_->addButton());
}

std::vector<std::string> NetherrealmPage::chartLines() const {
    std::vector<std::string> out;
    // Following the game its own count: affixes_ then has a few lines more.
    const auto base = follow_->isChecked() && game_ ? std::ranges::count_if(game_->modifiers, &gamelog::MapEntry::Modifier::base) : static_cast<std::ptrdiff_t>(affixes_.size());
    for (int id : active_) {
        for (const std::string& l : chart_->node(id)->lines)
            if (tob::readMapLine(l).kind != Kind::NoEffect) out.push_back(l);
        for (std::string& l : tob::VoidChart::countedOwn(*chart_->node(id), static_cast<int>(base)))
            if (std::ranges::none_of(affixes_, [&](const Affix& a) { return a.text.toStdString() == l; })) out.push_back(std::move(l));   // else the log had it after all
    }
    return out;
}

void NetherrealmPage::readChart(std::vector<gamelog::MapEntry::Modifier>& others) {
    logActivities_.emplace();
    std::vector<std::string> lines;
    std::vector<std::size_t> of;
    for (std::size_t i = 0; i < others.size(); ++i) {
        for (const QString& l : QString::fromStdString(others[i].text).replace("\\n", "\n").split('\n')) {   // the log writes a line break out
            lines.push_back(l.simplified().toStdString());
            of.push_back(i);
        }
    }
    for (const auto& m : game_->modifiers)
        for (const Activity& a : activities_)
            if (m.text == a.present && !logActivities_->contains(QString::fromStdString(a.key))) *logActivities_ << QString::fromStdString(a.key);
    std::vector<std::vector<int>> logins;
    for (const QString& l : QSettings().value(kLogins).toStringList()) {
        std::vector<int>& nodes = logins.emplace_back();
        for (const QString& id : l.section('|', 1).split(' ')) nodes.push_back(id.toInt());
    }
    const tob::VoidChart::Read read = chart_->fromLines(lines, logins);
    active_ = read.nodes;
    if (chartWindow_) chartWindow_->setActive(active_, true);
    std::vector<gamelog::MapEntry::Modifier> left;
    for (std::size_t i = 0; i < others.size(); ++i)
        if (std::ranges::any_of(read.left, [&](std::size_t l) { return of[l] == i; })) left.push_back(others[i]);
    others = std::move(left);
}

void NetherrealmPage::setChart(const tob::VoidChart::Nodes& active) {
    active_ = active;
    logActivities_.reset();
    if (chartWindow_) chartWindow_->setActive(active_);
    changed(true);
}

VoidChartWindow* NetherrealmPage::openChart() {
    if (!chartWindow_) {
        chartWindow_ = new VoidChartWindow(*chart_, this);
        connect(chartWindow_, &VoidChartWindow::changed, this, [this] { setChart(chartWindow_->active()); });
    }
    chartWindow_->setActive(active_, logActivities_.has_value());
    chartWindow_->show();
    chartWindow_->raise();
    chartWindow_->activateWindow();
    return chartWindow_;
}

void NetherrealmPage::showChart() {
    const auto cost = chart_->cost(active_);
    double damage = 1.0;
    for (const std::string& l : chartLines()) damage *= tob::readMapLine(l).damageFactor;
    QString label = active_.empty() ? tr("Void Chart") : tr("Void Chart: %1/%2 Star Talents").arg(cost.star).arg(chart_->starTalents());
    if (damage < 1.0) label += ", " + tr("%1 damage").arg(signedPercent(damage - 1.0));
    chartButton_->setText(label);
    chartButton_->setToolTip(tr("Set your Void Chart: its active nodes change every map.\nFollow my game fills it in as you enter one."));
}

void NetherrealmPage::showMobs() {
    if (report_.mobs.empty()) return mobTable_->clear();
    std::vector<MobTable::Row> rows{{tr("Native"), {}, false, {}}};
    for (const QString& key : activityKeys()) {
        const bool own = std::ranges::none_of(slots_, [&](const QString& s) { const json* i = s.isEmpty() ? nullptr : item(s); return i && text(*i, "activity") == key; });
        const bool there = logActivities_ ? logActivities_->contains(key) : false;
        rows.push_back({activityName(key.toStdString()), key, added_.contains(key) && own && !there, {}});
    }
    for (MobTable::Row& row : rows)
        for (const auto& r : report_.rows)
            if (r.line.mobs && r.line.mobs->activity == row.activity.toStdString()) row.why << shownAffix(QString::fromStdString(r.line.text));
    mobTable_->show(rows, report_.mobs, report_.town.dps, shortNumber);
}

void NetherrealmPage::save() const {
    json affixes = json::array(), items = json::array();
    for (const Affix& a : affixes_) affixes.push_back({{"text", a.text.toStdString()}, {"danger", a.danger}});
    for (const QString& s : slots_) items.push_back(s.toStdString());
    json added = json::array();
    for (const QString& a : added_) added.push_back(a.toStdString());
    json kept = {{"timemark", timemark_->currentIndex()}, {"map", map_->currentData(kKeyRole).toString().toStdString()}, {"affixes", affixes}, {"slots", items}, {"chart", active_}, {"activities", added}};
    if (logActivities_) {
        kept["log_activities"] = json::array();
        for (const QString& a : *logActivities_) kept["log_activities"].push_back(a.toStdString());
    }
    QSettings().setValue(kSetting, QString::fromStdString(kept.dump()));
}

void NetherrealmPage::restore() {
    const json kept = json::parse(QSettings().value(kSetting).toString().toStdString(), nullptr, false);
    if (!kept.is_object()) return;
    try {
        if (const int t = kept.value("timemark", -1); t >= 0 && t < timemark_->count()) timemark_->setCurrentIndex(t);
        map_->setCurrentIndex(std::max(0, map_->findData(text(kept, "map"), kKeyRole)));
        for (const json& a : listIn(kept, "affixes")) affixes_.push_back({text(a, "text"), a.value("danger", 0)});
        const json& items = listIn(kept, "slots");
        for (std::size_t s = 0; s < slots_.size() && s < items.size(); ++s)
            if (const QString name = QString::fromStdString(items[s].get<std::string>()); const json* i = item(name))
                if (fits(static_cast<int>(s), *i)) slots_[s] = name;   // an older version took two Probes
        for (const json& id : listIn(kept, "chart"))
            if (chart_->node(id.get<int>())) active_.insert(id.get<int>());
        for (const json& a : listIn(kept, "activities")) added_ << QString::fromStdString(a.get<std::string>());
        if (kept.contains("log_activities")) {
            logActivities_.emplace();
            for (const json& a : listIn(kept, "log_activities")) *logActivities_ << QString::fromStdString(a.get<std::string>());
        }
    } catch (const json::exception&) {   // settings of another version: start empty
        active_.clear();
        added_.clear();
        logActivities_.reset();
        affixes_.clear();
        slots_.fill({});
    }
}

QStringList NetherrealmPage::knownAffixes() const {
    QStringList out;
    for (const Affix& a : known_) out << a.text;
    return out;
}

QStringList NetherrealmPage::affixes() const {
    QStringList out;
    for (std::size_t i = 0; i < affixes_.size(); ++i) {
        const auto labels = affixRows_[i]->findChildren<QLabel*>();
        out << QString(affixes_[i].danger, '!') + affixes_[i].text + " | " + (labels.size() > 1 ? labels[1]->text().remove(QRegularExpression("<[^>]*>")) : QString());
    }
    return out;
}

QStringList NetherrealmPage::slotNames() const {
    QStringList out;
    for (std::size_t s = 0; s < slots_.size(); ++s)
        if (!slots_[s].isEmpty()) out << slots_[s];
    return out;
}

QStringList NetherrealmPage::rows(bool all) const {
    QStringList out;
    for (int r = 0; r < table_->rowCount(); ++r) {
        if (!all && table_->isRowHidden(r)) continue;
        QStringList cells;
        for (int c = 0; c < 4; ++c) cells << table_->item(r, c)->text();
        out << cells.join(" | ");
    }
    return out;
}

QString NetherrealmPage::statusText() const { return status_->text(); }
