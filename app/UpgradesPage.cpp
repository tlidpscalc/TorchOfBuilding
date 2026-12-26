#include "UpgradesPage.h"
#include "GameImages.h"
#include "PassThread.h"
#include "Preferences.h"
#include "Editors.h"
#include "EngineWords.h"
#include "GearView.h"
#include "Lang.h"
#include "SkillBoard.h"
#include "SkillCard.h"
#include "Theme.h"
#include "UpgradeCard.h"
#include "UpgradeMoreCards.h"

#include "tob/Build.h"
#include "tob/Defence.h"
#include "tob/Upgrades.h"

#include <QBuffer>
#include <QCheckBox>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <tuple>

namespace {

// 7.941e12 -> "7.941T".
QString shortNumber(double v) {
    static const char* kSuffix[] = {"", "K", "M", "B", "T", "Qa", "Qi"};
    int i = 0;
    while (std::abs(v) >= 1000.0 && i < 6) {
        v /= 1000.0;
        ++i;
    }
    return QString::number(v, 'f', i == 0 ? 1 : 3) + kSuffix[i];
}

QString percent(double change, int decimals = 2) {
    return (change >= 0 ? "+" : "") + QString::number(change * 100.0, 'f', decimals) + "%";
}

QTableWidgetItem* cell(const QString& text, bool right = false) {
    auto* item = new QTableWidgetItem(text);
    if (right) item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return item;
}

QTableWidget* table(const QStringList& headers) {
    auto* t = new QTableWidget(0, static_cast<int>(headers.size()));
    t->setHorizontalHeaderLabels(headers);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    t->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    t->verticalHeader()->setVisible(false);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    return t;
}

QStringList rowsOf(const QTableWidget* t) {
    QStringList out;
    for (int r = 0; r < t->rowCount(); ++r) {
        QStringList cells;
        for (int c = 0; c < t->columnCount(); ++c) cells << (t->item(r, c) ? t->item(r, c)->text() : QString());
        out << cells.join(" | ");
    }
    return out;
}

QLabel* note(const QString& text) {
    auto* l = new QLabel(text);
    l->setWordWrap(true);
    return l;
}

// At low priority (beginPassThread), and not every thread (Settings > Performance): the app, and a game beside it, stay quick
// while it looks.
int searchThreads() { return prefs::upgradeThreads(static_cast<int>(std::thread::hardware_concurrency()), prefs::lightUpgrades()); }

} // namespace

// The builds worked out so far, by a hash of all of the build, so a search after a rule changed, or after a set was applied
// and undone, does not work the same ones out again. A build's numbers never change while the app runs, so nothing in here
// goes stale; it only starts over when it holds a lot. Used by the search's threads at once.
class KnownBuilds {
public:
    void startSearch() {
        const std::lock_guard lock(mutex_);
        if (known_.size() > kMost) known_.clear();
    }
    // buildDps, `look` called first with what the rules read: NaN without the DPS when it returns false.
    double dps(const tob::GameData& data, const nlohmann::json& build, const std::function<bool(const UpgradeRules::Kept&)>& look) {
        const QByteArray key = keyOf(build);
        std::optional<Known> known;
        {
            const std::lock_guard lock(mutex_);
            if (const auto it = known_.find(key); it != known_.end()) known = it->second;
        }
        if (known) {
            if (!look(known->kept)) return std::numeric_limits<double>::quiet_NaN();
            if (known->dps) return *known->dps;
        }
        std::optional<UpgradeRules::Kept> kept;
        bool wanted = true;
        const double dps = tob::buildDps(data, build, [&](const tob::Defences& d) {
            kept.emplace(d);
            return wanted = known || look(*kept);
        });
        if (kept) {   // else it has no main skill: nothing to look at
            const std::lock_guard lock(mutex_);
            known_[key] = {*kept, wanted ? std::optional(dps) : std::nullopt};
        }
        return dps;
    }

private:
    struct Known {
        UpgradeRules::Kept kept;
        std::optional<double> dps;   // none: a rule it broke stopped it there
    };
    static constexpr std::size_t kMost = 50000;   // ~20 MB
    static QByteArray keyOf(const nlohmann::json& build) {
        const std::vector<std::uint8_t> bytes = nlohmann::json::to_msgpack(build);
        return QCryptographicHash::hash(QByteArrayView(bytes.data(), static_cast<qsizetype>(bytes.size())), QCryptographicHash::Blake2b_160);
    }
    std::mutex mutex_;
    std::map<QByteArray, Known> known_;
};

namespace {

std::optional<tob::Defences> defencesOf(const tob::GameData& data, const nlohmann::json& build) {
    try {
        return tob::buildDefences(data, build);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

// What the build loses in defence: a set found for its DPS may give up Life or a resistance.
QString lossesOf(const tob::Defences& was, const tob::Defences& now) {
    QStringList out;
    const auto pool = [&](const char* name, double a, double b) {
        if (a > 0.0 && b < a * 0.98) out << QString("%1 %2%").arg(UpgradesPage::tr(name)).arg(std::round((b / a - 1.0) * 100.0));
    };
    pool(QT_TRANSLATE_NOOP("UpgradesPage", "Max Life"), was.maxLife, now.maxLife);
    pool(QT_TRANSLATE_NOOP("UpgradesPage", "Max Energy Shield"), was.maxEnergyShield, now.maxEnergyShield);
    const auto resistance = [&](const char* name, const tob::Defences::Resistance& a, const tob::Defences::Resistance& b) {
        if (b.effective < a.effective - 0.5) out << UpgradesPage::tr("%1 %2% to %3%%4").arg(UpgradesPage::tr(name)).arg(std::round(a.effective)).arg(std::round(b.effective))
                                                             .arg(b.total >= b.max - 0.05 ? UpgradesPage::tr(" (still capped)") : QString());
    };
    resistance(QT_TRANSLATE_NOOP("UpgradesPage", "Fire Resistance"), was.fire, now.fire);
    resistance(QT_TRANSLATE_NOOP("UpgradesPage", "Cold Resistance"), was.cold, now.cold);
    resistance(QT_TRANSLATE_NOOP("UpgradesPage", "Lightning Resistance"), was.lightning, now.lightning);
    resistance(QT_TRANSLATE_NOOP("UpgradesPage", "Erosion Resistance"), was.erosion, now.erosion);
    return out.join(", ");
}

QString colourOf(double change) {
    const theme::Tokens& t = theme::current();
    return (std::abs(change) < 5e-5 ? t.muted : change > 0 ? t.gain : t.loss).name();
}

} // namespace

UpgradesPage::UpgradesPage(const tob::GameData& data, const CraftData& craftData, UpgradeOptions::Supports supports, QWidget* parent)
    : QWidget(parent), data_(data), craftData_(craftData), supports_(std::move(supports)), known_(std::make_shared<KnownBuilds>()) {
    auto* layout = new QVBoxLayout(this);
    auto* tabs = new QTabWidget;
    tabs->setObjectName("upgradeTabs");
    tabs->addTab(upgradesTab(), tr("Upgrades"));
    tabs->addTab(weightsTab(), tr("Stat weights"));
    tabs->addTab(partsTab(), tr("DPS breakdown"));
    layout->addWidget(tabs);
    restyle();
    theme::onChange(this, [this] {
        restyle();
        showSets();
    });
}

UpgradesPage::~UpgradesPage() { stopRun(); }

namespace {
constexpr int kListWidth = 760;   // wider, a row's numbers are too far from its text
const char* kHello = QT_TRANSLATE_NOOP("UpgradesPage", "Finds the gear and support changes that raise your DPS most together.");
}

QWidget* UpgradesPage::upgradesTab() {
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setSpacing(8);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    find_ = new QPushButton(tr("Find upgrades"));
    find_->setObjectName("findUpgrades");
    find_->setToolTip(tr("Tries new affixes (the best tier the item can craft), uncorroded legendaries and other supports, all at the Default roll. "
                      "It also finds changes that only pay off together."));
    row->addWidget(find_);
    most_ = new QSpinBox;
    most_->setObjectName("upgradeMost");
    most_->setRange(1, 5);
    most_->setPrefix(tr("Up to "));
    most_->setSuffix(tr(" changes"));
    connect(most_, &QSpinBox::valueChanged, this, [this](int n) { most_->setSuffix(n == 1 ? tr(" change") : tr(" changes")); });
    most_->setValue(3);
    most_->setToolTip(tr("The most changes in one set. More take longer to look for."));
    row->addWidget(most_);
    rulesButton_ = new QToolButton;
    rulesButton_->setObjectName("upgradeRulesButton");
    rulesButton_->setCheckable(true);
    rulesButton_->setToolTip(tr("What every set must keep, such as capped resistances, and what may change"));
    row->addWidget(rulesButton_);
    keep_ = new QToolButton;
    keep_->setObjectName("upgradeKeep");
    keep_->setText(tr("Keep parts of the build..."));
    keep_->setToolTip(tr("The items and skills to leave as they are"));
    keep_->setPopupMode(QToolButton::InstantPopup);
    keep_->setStyleSheet("QToolButton::menu-indicator { image: none; }");   // it covers the text
    keepMenu_ = new QMenu(keep_);
    keep_->setMenu(keepMenu_);
    connect(keepMenu_, &QMenu::aboutToShow, this, &UpgradesPage::fillKeepMenu);
    row->addStretch();
    v->addLayout(row);
    rules_ = new UpgradeRulesPanel(keep_);
    rules_->setMaximumWidth(kListWidth);
    rules_->hide();
    v->addWidget(rules_);
    v->addWidget(rulesNote_ = note({}));
    rulesNote_->setObjectName("upgradeRulesNote");
    UpgradeRules saved;
    saved.load();
    rules_->setRules(saved);
    connect(rulesButton_, &QToolButton::toggled, this, [this](bool on) {
        rules_->setVisible(on);
        showRules();
    });
    connect(rules_, &UpgradeRulesPanel::shown, this, &UpgradesPage::showRulesNow);
    connect(rules_, &UpgradeRulesPanel::changed, this, [this] {
        showRules();
        if (!sets_.empty() && !stale_) setStatus(tr("The rules changed. Find upgrades again to follow them."));
    });
    showRules();
    v->addWidget(costRow_ = costRow());
    progress_ = new QProgressBar;
    progress_->setTextVisible(false);
    progress_->setMaximumHeight(6);
    progress_->hide();
    v->addWidget(progress_);
    status_ = note(tr(kHello));
    status_->setObjectName("upgradeStatus");
    v->addWidget(status_);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* list = new QWidget;
    list->setMaximumWidth(kListWidth);
    cards_ = new QVBoxLayout(list);
    cards_->setSpacing(8);
    cards_->setContentsMargins(0, 0, 0, 0);
    cards_->addStretch();
    scroll->setWidget(list);
    v->addWidget(scroll, 1);
    connect(find_, &QPushButton::clicked, this, [this] {
        if (running_) {
            *cancel_ = true;
            find_->setEnabled(false);
            find_->setText(tr("Stopping..."));
        } else {
            rulesButton_->setChecked(false);   // the sets get the room
            findUpgrades();
        }
    });
    return page;
}

// The button that starts a tab's work stands out; while it runs it is a plain one.
void UpgradesPage::restyle() {
    const theme::Tokens& t = theme::current();
    const QString start = QString("QPushButton { background: %1; color: %2; border-color: %1; font-weight: bold; }"
                                  "QPushButton:hover { border-color: %3; }")
                              .arg(t.chosen.name(), t.chosenText.name(), t.textStrong.name());
    for (QPushButton* b : {find_, calculate_[0], calculate_[1]}) b->setStyleSheet(running_ ? QString() : start);
    rules_->restyle();
    for (QLabel* l : {rulesNote_, status_, priceNote_, tableStatus_[0], tableStatus_[1]}) l->setStyleSheet("color: " + t.muted.name());
}

void UpgradesPage::setStatus(const QString& text, const QString& more) {
    status_->setText(text);
    status_->setToolTip(more);
}

// --- Crafting cost ---------------------------------------------------------------------------------

namespace {
constexpr int kPriceIds[] = {100200, 200028, 200029, 200030};   // the only ones kept between runs
constexpr qint64 kPricesOldSeconds = 3600;
}

QWidget* UpgradesPage::costRow() {
    auto* box = new QWidget;
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    auto* row = new QHBoxLayout;
    cost_ = new QCheckBox(tr("Crafting cost"));
    cost_->setObjectName("upgradeCost");
    cost_->setToolTip(tr("Shows what a set's new affixes cost to craft on average, in Flame Elementium. Gets ember prices from tlicompanion.com; "
                      "nothing about you or your build is sent."));
    row->addWidget(cost_);
    budget_ = new QSpinBox;
    budget_->setObjectName("upgradeBudget");
    budget_->setRange(0, 10'000'000);
    budget_->setSingleStep(500);
    budget_->setGroupSeparatorShown(true);
    budget_->setPrefix(tr("Budget: "));
    budget_->setSuffix(tr(" FE"));
    budget_->setSpecialValueText(tr("Any budget"));
    budget_->setToolTip(tr("The most a set's affixes may cost to craft. Only crafted affixes have a price; other changes are not counted."));
    row->addWidget(budget_);
    row->addStretch();
    v->addLayout(row);
    priceNote_ = note({});
    priceNote_->setObjectName("upgradePriceNote");
    priceNote_->setOpenExternalLinks(true);
    v->addWidget(priceNote_);
    box->hide();   // until offerPrices
    connect(cost_, &QCheckBox::toggled, this, [this](bool on) {
        if (!QCoreApplication::organizationName().isEmpty()) QSettings().setValue("upgrades/craftCost", on);
        if (on) askPrices();
        showPriceNote();
        showSets();
    });
    return box;
}

void UpgradesPage::offerPrices() {
    costRow_->show();
    const QSettings settings;
    prices_.asOf = settings.value("upgrades/pricesAsOf").toDateTime();
    for (const int id : kPriceIds)
        if (const double fe = settings.value(QString("upgrades/price%1").arg(id)).toDouble(); fe > 0.0) prices_.fe[id] = fe;
    const QSignalBlocker quiet(cost_);   // it asks once the page is shown
    cost_->setChecked(settings.value("upgrades/craftCost", false).toBool());
    showPriceNote();
}

void UpgradesPage::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (cost_->isChecked()) askPrices();
}

void UpgradesPage::askPrices() {
    if (asking_ || (prices_.complete() && prices_.asOf.secsTo(QDateTime::currentDateTime()) < kPricesOldSeconds)) return;
    asking_ = true;
    showPriceNote();
    emit pricesWanted();
}

void UpgradesPage::setPrices(const std::map<int, double>& prices, const QString& error) {
    asking_ = false;
    priceError_ = error;
    if (!prices.empty()) {
        prices_ = {};
        prices_.asOf = QDateTime::currentDateTime();
        QSettings settings;
        settings.setValue("upgrades/pricesAsOf", prices_.asOf);
        for (const int id : kPriceIds) {
            const QString key = QString("upgrades/price%1").arg(id);
            if (const auto it = prices.find(id); it != prices.end()) {
                prices_.fe[id] = it->second;
                settings.setValue(key, it->second);
            } else {
                settings.remove(key);
            }
        }
        if (!prices_.complete()) priceError_ = tr("an ember has no price now");
    }
    showPriceNote();
    showSets();
}

bool UpgradesPage::costs() const { return cost_->isChecked() && prices_.complete(); }

void UpgradesPage::showPriceNote() {
    priceNote_->setVisible(cost_->isChecked());
    budget_->setVisible(costs());
    budget_->setEnabled(costs() && !running_);
    QString text, more;
    if (asking_) text = tr("Getting prices...");
    else if (!prices_.complete()) text = tr("No prices: %1.").arg(priceError_.isEmpty() ? tr("not fetched yet") : priceError_);
    else {
        text = tr("Prices: <a style='color:%1' href='https://tlicompanion.com'>tlicompanion.com</a>").arg(theme::current().link.name());
        QStringList each;
        for (const int id : {200028, 200029, 200030}) {
            text += QString(" &nbsp; %1&nbsp;%2").arg(icon(id)).arg(prices_.fe.at(id), 0, 'g', 3);
            each << QString("%1: %2 FE").arg(lang::name(craftMaterialName(id))).arg(prices_.fe.at(id), 0, 'g', 3);
        }
        const QLocale dates = lang::english() ? QLocale::c() : QLocale(lang::running());
        more = each.join('\n') + "\n" + tr("From %1").arg(dates.toString(prices_.asOf, tr("d MMM hh:mm"))) +
               (priceError_.isEmpty() ? QString() : tr("; newer ones could not be fetched")) + "\n\n" +
               tr("Costs are averages from the odds the game shows, so luck can change them a lot.");
    }
    priceNote_->setText(text);
    priceNote_->setToolTip(more);
}

UpgradesPage::Cost UpgradesPage::costOf(const UpgradeOptions& options, const std::vector<int>& which) const {
    Cost out;
    for (int i : which) {
        const UpgradeChange& c = options.changes()[static_cast<std::size_t>(i)];
        const auto cost = c.craft ? estimateCraft(*c.craft, prices_) : std::nullopt;
        if (!cost) {
            ++out.unpriced;
            out.each.emplace_back();
            continue;
        }
        out.fe += cost->total();
        for (const CraftUse& use : cost->uses) {
            auto it = std::ranges::find(out.uses, use.id, &CraftUse::id);
            if (it == out.uses.end()) it = out.uses.insert(out.uses.end(), {use.id, 0.0, 0.0});
            it->count += use.count * cost->tries();
            it->fe += use.fe * cost->tries();
        }
        out.each.push_back(cost);
    }
    return out;
}

QString UpgradesPage::icon(int id) const {
    const int size = fontMetrics().height() + 2;
    const qreal ratio = devicePixelRatioF();
    static std::map<std::tuple<int, int, qreal>, QString> made;
    const auto [it, isNew] = made.try_emplace({id, size, ratio});
    if (!isNew) return it->second;
    const QPixmap picture = currencyImage(id);
    if (picture.isNull()) return it->second = lang::name(craftMaterialName(id));
    // Scaled here: a label draws a large picture made small roughly.
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    const int pixels = qRound(size * ratio);
    picture.scaled(pixels, pixels, Qt::KeepAspectRatio, Qt::SmoothTransformation).toImage().save(&buffer, "PNG");
    return it->second = QString("<img src='data:image/png;base64,%1' width='%2' height='%2' style='vertical-align: middle'>")
                            .arg(QString::fromLatin1(png.toBase64()))
                            .arg(size);
}

QString UpgradesPage::tryText(const CraftEstimate& cost) const {
    QStringList uses;
    for (const CraftUse& use : cost.uses) uses << icon(use.id) + "&nbsp;" + QString::number(use.count);
    return tr("%1 &nbsp;× %2 tries").arg(uses.join(" &nbsp;"), aboutText(cost.tries()));
}

QLayout* UpgradesPage::calculateRow(int tab) {
    auto* row = new QHBoxLayout;
    row->addWidget(calculate_[tab] = new QPushButton(tr("Calculate")));
    row->addWidget(tableStatus_[tab] = note({}), 1);
    return row;
}

QWidget* UpgradesPage::weightsTab() {
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->addWidget(note(tr("What each affix would add on its own. Write one per row:")));
    lines_ = new QPlainTextEdit;
    QStringList defaults;
    for (const std::string& l : tob::defaultUpgradeLines()) defaults << QString::fromStdString(l);
    lines_->setPlainText(defaults.join('\n'));
    lines_->setMaximumHeight(110);
    v->addWidget(lines_);
    v->addLayout(calculateRow(0));
    weights_ = table({tr("Affix"), tr("DPS"), tr("Change")});
    v->addWidget(weights_, 1);
    connect(calculate_[0], &QPushButton::clicked, this, &UpgradesPage::calculate);
    return page;
}

QWidget* UpgradesPage::partsTab() {
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->addWidget(note(tr("How much DPS each part of the build holds up.")));
    v->addLayout(calculateRow(1));
    parts_ = table({tr("Part"), tr("Kind"), tr("DPS without"), tr("Worth")});
    v->addWidget(parts_, 1);
    connect(calculate_[1], &QPushButton::clicked, this, &UpgradesPage::calculate);
    return page;
}

void UpgradesPage::setBuild(const nlohmann::json* build) {
    build_ = build;
    buildChanged();
}

void UpgradesPage::showRulesNow() {
    if (!build_) return;
    if (const auto now = defencesOf(data_, *build_)) rules_->setNow(*now);
}

void UpgradesPage::buildChanged() {
    if (running_) changedInRun_ = true;
    if (rules_->isVisible()) showRulesNow();
    if (weights_->rowCount() > 0)
        for (QLabel* l : tableStatus_) l->setText(tr("The build changed. Calculate again."));
    if (sets_.empty() || stale_) return;
    stale_ = true;
    setStatus(tr("The build changed. Find upgrades again to use these."));
    showSets();
}

void UpgradesPage::fillKeepMenu() {
    keepMenu_->clear();
    if (!build_) return;
    for (const auto& [part, name] : UpgradeOptions::parts(*build_, rules_->rules().kept())) {
        QAction* a = keepMenu_->addAction(enginewords::shown(name));
        a->setCheckable(true);
        a->setChecked(kept_.contains(part));
        connect(a, &QAction::toggled, this, [this, part = part](bool on) {
            if (on) kept_.insert(part);
            else kept_.erase(part);
            keep_->setText(kept_.empty() ? tr("Keep parts of the build...") : tr("Keep parts of the build (%1)...").arg(kept_.size()));
            showRules();
        });
    }
}

void UpgradesPage::showRules() {
    QStringList words = rules_->rules().inWords();
    if (!kept_.empty()) words << (kept_.size() == 1 ? tr("1 part kept") : tr("%1 parts kept").arg(kept_.size()));
    rulesButton_->setText(words.isEmpty() ? tr("Rules") : tr("Rules (%1)").arg(words.size()));
    rulesNote_->setText(tr("Rules: %1").arg(words.join(" · ")));
    rulesNote_->setVisible(!words.isEmpty() && !rulesButton_->isChecked());
}

void UpgradesPage::setRules(const UpgradeRules& rules) {
    rules_->setRules(rules);
    showRules();
}

// --- Running ---------------------------------------------------------------------------------------

// Runs `work` on a thread; what it returns shows its result, on the window's thread.
void UpgradesPage::start(std::function<std::function<void()>(const std::atomic<bool>& cancel)> work) {
    stopRun();
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    changedInRun_ = false;
    setRunning(true);
    thread_ = std::thread([this, run = ++run_, cancel = cancel_, work = std::move(work)] {
        beginPassThread();
        std::function<void()> show;
        try {
            show = work(*cancel);
        } catch (const std::exception& e) {
            show = [this, what = QString(e.what())] {
                setStatus(tr("Calculation failed: %1").arg(what));
                for (QLabel* l : tableStatus_) l->setText(tr("Calculation failed: %1").arg(what));
            };
        }
        QMetaObject::invokeMethod(this, [this, run, show] { finish(run, show); }, Qt::QueuedConnection);
    });
}

void UpgradesPage::finish(std::uint64_t run, const std::function<void()>& show) {
    if (run != run_ || !running_) return;
    thread_.join();
    setRunning(false);
    if (show) show();
}

void UpgradesPage::stopRun() {
    if (cancel_) *cancel_ = true;
    if (thread_.joinable()) thread_.join();
    running_ = false;
}

void UpgradesPage::setRunning(bool on) {
    running_ = on;
    find_->setEnabled(true);
    find_->setText(on ? tr("Stop") : tr("Find upgrades"));
    progress_->setVisible(on);
    progress_->setRange(0, 0);
    for (QPushButton* b : calculate_) b->setEnabled(!on);
    most_->setEnabled(!on);
    rules_->setEnabled(!on);
    cost_->setEnabled(!on);
    budget_->setEnabled(!on && costs());
    restyle();
}

void UpgradesPage::waitForTest() {
    while (running_) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    QCoreApplication::processEvents();   // new cards are shown by a queued call, which a busy machine had not reached yet
}

namespace {
constexpr double kMissingPoint = 0.02;   // for talent pages: a point below a rule weighs as much as 2% DPS
}

void UpgradesPage::findUpgrades() {
    if (!build_ || running_) return;
    auto options = std::make_shared<UpgradeOptions>(craftData_, data_, *build_, supports_, [&] {
        std::set<std::string> kept = rules_->rules().kept();
        kept.insert(kept_.begin(), kept_.end());
        return kept;
    }());
    if (options->changes().empty() && !options->hasPages()) {
        setStatus(tr("There is nothing to change: no worn gear and no supports, or your rules leave nothing to change."));
        return;
    }
    setStatus(tr("Trying %L1 changes together...").arg(options->changes().size()) + (options->hasPages() ? tr(" Talent pages first.") : QString()));
    const double budget = costs() ? budget_->value() : 0.0;
    std::vector<double> prices;   // of each change, 0 when it has none; those found later have none
    if (budget > 0.0)
        for (int i = 0; i < static_cast<int>(options->changes().size()); ++i) prices.push_back(costOf(*options, {i}).fe);
    start([this, options, budget, prices, rules = rules_->rules(), most = most_->value()](const std::atomic<bool>& cancel) -> std::function<void()> {
        QElapsedTimer clock;
        clock.start();
        const auto was = defencesOf(data_, options->build());
        known_->startSearch();
        const UpgradeRules::Kept rulesNow(was.value_or(tob::Defences{}));
        const int threads = searchThreads();
        const std::size_t prepared = options->prepare({[this, margins = rules.margins(rulesNow), ruled = was.has_value()](const nlohmann::json& b) {
                              // What breaks a rule counts against it, as another change would have to mend it.
                              double missing = 0.0;
                              const auto look = [&](const UpgradeRules::Kept& d) {
                                  for (double m : margins(d)) missing -= std::min(m, 0.0);
                                  return true;
                              };
                              const double dps = ruled ? known_->dps(data_, b, look) : tob::buildDps(data_, b);
                              return std::log(std::max(dps, 1e-9)) - kMissingPoint * missing;
                          },
                          threads, &cancel});
        tob::UpgradeSearch search;
        search.options = options->searchOptions();
        search.with = [&](const std::vector<int>& which) -> std::optional<nlohmann::json> {
            double cost = 0.0;
            if (budget > 0.0)
                for (int i : which) cost += static_cast<std::size_t>(i) < prices.size() ? prices[static_cast<std::size_t>(i)] : 0.0;
            if (cost > budget) return std::nullopt;
            return options->with(which);
        };
        search.without = [&](const std::string& place) { return options->without(place); };
        search.rules = was.has_value();
        search.dps = [this, margins = rules.margins(rulesNow), ruled = search.rules](const nlohmann::json& b, const auto& look) {
            return ruled ? known_->dps(data_, b, [&](const UpgradeRules::Kept& d) { return look(margins(d)); }) : tob::buildDps(data_, b);
        };
        search.maxChanges = most;
        search.threads = threads;
        search.onThread = [] { beginPassThread(); };
        search.cancel = &cancel;
        search.progress = [this](int step, int steps) {
            QMetaObject::invokeMethod(this, [this, step, steps] {
                progress_->setRange(0, steps);
                progress_->setValue(step);
            }, Qt::QueuedConnection);
        };
        tob::UpgradeSets found = tob::findUpgradeSets(search);
        found.runs += prepared;
        std::vector<Shown> shown;
        for (const tob::UpgradeSet& set : found.sets) {
            Shown s{set, {}, {}};
            for (int i : set.options) {
                const UpgradeChange& c = options->changes()[static_cast<std::size_t>(i)];
                s.lines << c.where + ": " + (c.from.isEmpty() ? QString("(empty)") : c.from) + " → " + c.to;
            }
            if (const auto now = defencesOf(data_, *options->with(set.options)); was && now) s.losses = lossesOf(*was, *now);
            shown.push_back(std::move(s));
        }
        const double seconds = static_cast<double>(clock.elapsed()) / 1000.0;
        return [this, options, found, shown, seconds, ruled = rules.restricts()] {
            options_ = options;
            sets_ = shown;
            base_ = found.base;
            stale_ = changedInRun_;
            QString text = !(found.base > 0.0)     ? tr("The build has no DPS to improve.")
                           : sets_.empty() && ruled ? tr("Nothing that adds DPS keeps your rules. Allow more changes, or loosen a rule.")
                           : sets_.empty() ? tr("No change that is allowed adds DPS.")
                                           : tr("DPS now: %1").arg(shortNumber(found.base));
            const auto names = [](const QStringList& of) {
                QStringList out;
                for (const QString& one : of) out << enginewords::shown(one);
                return out.join(", ");
            };
            QStringList more = {tr("Tried %L1 builds in %2 s.").arg(found.runs).arg(seconds, 0, 'f', 1)};
            if (found.stopped) text += tr(" · Stopped early");
            if (const auto left = options->unread().size() + options->corroded().size(); left > 0)
                text += left == 1 ? tr(" · Affixes of 1 item left alone") : tr(" · Affixes of %1 items left alone").arg(left);
            if (!options->unread().isEmpty()) more << tr("Affixes not tried on %1: not made in the Crafter.").arg(names(options->unread()));
            if (!options->corroded().isEmpty()) more << tr("Affixes left alone on %1: corroded gear cannot be crafted.").arg(names(options->corroded()));
            if (!options->custom().isEmpty()) more << tr("Not tried, as their affixes are custom lines: %1.").arg(names(options->custom()));
            if (stale_) text = tr("The build changed. Find upgrades again to use these.");
            setStatus(text, more.join('\n'));
            open_ = 0;
            showSets();
        };
    });
}

void UpgradesPage::calculate() {
    if (!build_ || running_) return;
    std::vector<std::string> lines;
    for (const QString& l : lines_->toPlainText().split('\n'))
        if (!l.trimmed().isEmpty()) lines.push_back(l.trimmed().toStdString());
    for (QLabel* l : tableStatus_) l->setText(tr("Calculating..."));
    start([this, build = *build_, lines](const std::atomic<bool>& cancel) -> std::function<void()> {
        const double base = tob::buildDps(data_, build);
        const auto weights = tob::statWeights(data_, build, lines, &cancel);
        const auto parts = tob::contributions(data_, build, &cancel);
        return [this, base, weights, parts] {
            weights_->setRowCount(0);
            for (const tob::StatWeight& w : weights) {
                const int r = weights_->rowCount();
                weights_->insertRow(r);
                weights_->setItem(r, 0, cell(enginewords::shown(QString::fromStdString(w.line))));
                weights_->setItem(r, 1, cell(shortNumber(w.dps), true));
                auto* change = cell(w.used ? percent(w.gain) : tr("Not used"), true);
                if (!w.used) {
                    change->setForeground(theme::current().error);
                    change->setToolTip(tr("The calculator does not read this affix (unsupported or no DPS effect)."));
                }
                weights_->setItem(r, 2, change);
            }
            parts_->setRowCount(0);
            for (const tob::Contribution& c : parts) {
                const int r = parts_->rowCount();
                parts_->insertRow(r);
                parts_->setItem(r, 0, cell(enginewords::shown(QString::fromStdString(c.name).replace('_', ' '))));
                parts_->setItem(r, 1, cell(enginewords::shown(QString::fromStdString(c.group))));
                parts_->setItem(r, 2, cell(shortNumber(c.dpsWithout), true));
                auto* w = cell(c.worth == 0.0 ? tr("Needed") : "x" + QString::number(c.worth, 'f', 3), true);
                w->setToolTip(c.worth == 0.0 ? tr("Without it the main skill deals no damage.")
                                             : tr("Removing it changes DPS by %1.").arg(percent(1.0 / c.worth - 1.0)));
                parts_->setItem(r, 3, w);
            }
            const QString text = changedInRun_ ? tr("The build changed. Calculate again.")
                                               : tr("DPS now: %1").arg(shortNumber(base));
            for (QLabel* l : tableStatus_) l->setText(text);
        };
    });
}

// --- The sets --------------------------------------------------------------------------------------

void UpgradesPage::showSets() {
    hideChangeCard();
    shown_.clear();
    while (cards_->count() > 0) {
        QLayoutItem* item = cards_->takeAt(0);
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();   // it may be the card whose Apply led here
        }
        delete item;
    }
    for (std::size_t i = 0; i < sets_.size(); ++i) {
        shown_.push_back(card(i));
        cards_->addWidget(shown_.back());
    }
    cards_->addStretch();
    openCard(open_);
}

void UpgradesPage::openCard(int i) {
    open_ = i;
    for (int k = 0; k < static_cast<int>(shown_.size()); ++k) shown_[static_cast<std::size_t>(k)]->setOpen(k == i);
}

QPixmap UpgradesPage::pictureOf(const UpgradeChange& change) const {
    if (change.kind == UpgradeChange::Kind::Support) {
        const std::string name = change.entry.value("name", "");
        return skillIcon(data_.skill(name), QString::fromStdString(name));
    }
    if (change.kind == UpgradeChange::Kind::Legendary) return itemPicture(change.entry);
    if (change.kind != UpgradeChange::Kind::Affix) return upgradePicture(*options_, change);
    const nlohmann::json* worn = options_->wornItem(change.slot);
    return worn ? itemPicture(*worn) : QPixmap();
}

void UpgradesPage::showChangeCard(std::size_t i, int k, const QRect& anchor) {
    if (!options_ || i >= sets_.size()) return;
    const std::vector<int>& which = sets_[i].set.options;
    const auto change = [&](int o) -> const UpgradeChange& { return options_->changes()[static_cast<std::size_t>(o)]; };
    const UpgradeChange& c = change(which[static_cast<std::size_t>(k)]);
    const theme::Tokens& t = theme::byId("game");   // the cards are dark in every theme
    const auto line = [](const QColor& colour, const QString& name, const QString& text) {
        return QString("<span style='color:%1'>%2:</span> %3").arg(colour.name(), name, text.toHtmlEscaped());
    };
    if (c.kind == UpgradeChange::Kind::Support) {
        const std::string name = c.entry.value("name", "");
        const SkillCard::Roll roll = supportRollOf(data_.skills, c.entry);
        const bool rolled = roll.stars > 0 || !roll.rolled.empty();
        SkillCard::showFor(data_.skill(name), c.title, rolled ? 0 : c.entry.value("level", 20), c.from.isEmpty() ? QString() : line(t.loss, tr("Replaces"), lang::skill(c.from)), anchor,
                           rolled ? &roll : nullptr, screen(), true);
        return;
    }
    if (c.kind != UpgradeChange::Kind::Affix && c.kind != UpgradeChange::Kind::Legendary) {
        if (!popup_) popup_ = new ItemCardPopup(this);
        popup_->setDetails(false);
        popup_->showCard(upgradeCard(*options_, which, static_cast<std::size_t>(k), data_.boards), anchor);
        return;
    }
    if (!itemCard_) return;
    const auto build = options_->with(which);
    if (!build) return;
    for (const auto& item : build->value("items", nlohmann::json::array())) {
        if (item.value("slot", "") != c.slot) continue;
        ItemCard card = inLanguage(itemCard_(item));
        if (c.kind == UpgradeChange::Kind::Legendary) {
            if (!c.from.isEmpty()) card.notes << line(t.loss, tr("Replaces"), enginewords::shown(c.from));
        } else {
            for (const int o : which)
                if (const UpgradeChange& other = change(o); other.kind == UpgradeChange::Kind::Affix && other.slot == c.slot) {
                    card.notes << line(t.gain, tr("New"), enginewords::shown(other.title));
                    if (!other.from.isEmpty()) card.notes << line(t.loss, tr("Gone"), enginewords::shown(other.from));
                }
        }
        if (!popup_) popup_ = new ItemCardPopup(this);
        popup_->setDetails(cardDetails_ && cardDetails_());
        popup_->showCard(card, anchor);
        return;
    }
}

void UpgradesPage::hideChangeCard() {
    if (popup_) popup_->hide();
    SkillCard::hideCard();
}

UpgradeCard* UpgradesPage::card(std::size_t i) {
    const Shown& s = sets_[i];
    const std::size_t n = s.set.options.size();
    UpgradeCard::Content out;
    out.gain = percent(s.set.dps / base_ - 1.0, 1);
    out.dps = tr("%1 DPS").arg(shortNumber(s.set.dps));
    out.losses = s.losses;
    out.stale = stale_;
    const std::optional<Cost> cost = costs() ? std::optional(costOf(*options_, s.set.options)) : std::nullopt;
    if (cost) {
        const QString unpriced = cost->unpriced > 0 ? tr("No price for %1 of the changes.").arg(cost->unpriced) : QString();
        if (cost->fe > 0.0) {
            QStringList uses, tip = {tr("To craft, on average:")};
            for (const CraftUse& use : cost->uses) {
                uses << icon(use.id) + "&nbsp;" + aboutText(use.count);
                tip << QString("%1 %2: %3").arg(aboutText(use.count), lang::name(craftMaterialName(use.id)), feText(use.fe));
            }
            if (!unpriced.isEmpty()) tip << unpriced;
            out.cost = icon(100300) + "&nbsp;" + aboutText(cost->fe) + (unpriced.isEmpty() ? "" : "+");
            out.costTip = tip.join('\n');
            out.materials = uses.join(" &nbsp; ");
        } else {
            out.cost = tr("<span style='color:%1'>No price</span>").arg(theme::current().muted.name());
            out.costTip = tr("Only affixes crafted on gear have a price.");
        }
    }
    for (std::size_t k = 0; k < n; ++k) {
        const UpgradeChange& c = options_->changes()[static_cast<std::size_t>(s.set.options[k])];
        UpgradeCard::Change row;
        row.picture = pictureOf(c);
        row.title = enginewords::shown(c.title);
        row.detail = enginewords::shown(c.detail);
        row.under = enginewords::shown(c.place) + " · " + (c.from.isEmpty() ? tr("Empty now") : tr("Replaces %1").arg(enginewords::shown(c.from)));
        if (n > 1) {
            row.alone = s.set.alone[k] / base_ - 1.0;
            row.forRules = s.set.forRules[k] && !(s.set.without[k] < s.set.dps * 0.999);
            row.needsRest = row.alone < 5e-5;
            row.gain = percent(row.alone, 1);
            row.gainTip = tr("On its own: %1\nThe set without it: %2").arg(row.gain, percent(s.set.without[k] / s.set.dps - 1.0, 1));
            if (s.set.forRules[k]) row.gainTip += "\n" + tr("Without it the set breaks a rule");
        }
        if (cost) {
            if (cost->each[k]) row.craft = tryText(*cost->each[k]);
            row.cost = cost->each[k] ? feText(cost->each[k]->total()) : tr("No price");
        }
        out.changes.push_back(std::move(row));
    }
    auto* made = new UpgradeCard(out);
    connect(made, &UpgradeCard::applied, this, [this, i] { applySet(i); });
    connect(made, &UpgradeCard::hovered, this, [this, i](int k, const QRect& anchor) { showChangeCard(i, k, anchor); });
    connect(made, &UpgradeCard::left, this, &UpgradesPage::hideChangeCard);
    connect(made, &UpgradeCard::toggled, this, [this, i](bool open) { openCard(open ? static_cast<int>(i) : -1); });
    return made;
}

nlohmann::json UpgradesPage::withSet(std::size_t i) const {
    return build_ && options_ && i < sets_.size() ? options_->applied(*build_, sets_[i].set.options) : nlohmann::json();
}

bool UpgradesPage::applySet(std::size_t i) {
    if (stale_ || running_) return false;
    const nlohmann::json build = withSet(i);
    if (build.is_null()) return false;
    emit applyRequested(build);
    return true;
}

QString UpgradesPage::status() const { return status_->text() + (status_->toolTip().isEmpty() ? "" : "\n" + status_->toolTip()); }
QStringList UpgradesPage::weightRows() const { return rowsOf(weights_); }
QStringList UpgradesPage::partRows() const { return rowsOf(parts_); }
