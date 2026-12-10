#include "ModDps.h"

#include "DpsAsk.h"
#include "DpsStrip.h"
#include "Theme.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QListView>
#include <QCoreApplication>
#include <QPainter>
#include <QSettings>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

constexpr int kPauseMs = 80;   // without an edit, before values are worked out
constexpr std::size_t kCacheMost = 20000;

// Every window's values and check box, to follow the "Affix DPS %" setting.
std::vector<ModDps*>& everyModDps() {
    static std::vector<ModDps*> all;
    return all;
}
std::vector<QPointer<QCheckBox>>& everyOwnBox() {
    static std::vector<QPointer<QCheckBox>> all;
    return all;
}
bool& ownSetting() {
    static bool on = QSettings().value("modDpsOnItem", false).toBool();
    return on;
}

std::size_t hashOf(const std::string& key) { return std::hash<std::string>{}(key); }

} // namespace

// --- The value -------------------------------------------------------------------------------------

QString ModDpsValue::percent() const {
    if (!known) return QString::fromUtf8("…");
    if (std::isnan(change)) return QString::fromUtf8("–");
    if (std::isinf(change)) return amountText();
    return dpsPercent(change);
}

QString ModDpsValue::amountText() const {
    if (!known || !std::isfinite(amount) || amount == 0.0) return {};
    return QString(amount > 0 ? "+" : "-") + shortDps(std::abs(amount));
}

QColor ModDpsValue::colour(const QColor& ground) const {
    const theme::Tokens& t = theme::current();
    if (!known || old || std::isnan(change) || change == 0.0) return theme::readable(t.muted, ground);
    return theme::readable(change > 0 ? t.gain : t.loss, ground);
}

QString ModDpsValue::tip(bool own) const {
    if (!known || std::isnan(change)) return {};
    const QString dps = amountText();
    const QString text = std::isinf(change) ? dps + " DPS" : dpsPercent(change) + " DPS" + (dps.isEmpty() ? QString() : " (" + dps + ")");
    return (own ? "This mod on its own: " : "Picking this: ") + text;
}

void paintModDps(QPainter& p, const QRectF& r, const ModDpsValue& value, const QColor& ground) {
    p.save();
    QFont big = p.font();
    big.setBold(true);
    p.setFont(big);
    p.setPen(value.colour(ground));
    const QString amount = std::isinf(value.change) ? QString() : value.amountText();
    const double line = QFontMetricsF(big).height();
    QFont small = big;
    small.setBold(false);
    small.setPointSizeF(small.pointSizeF() * 0.82);
    const double under = amount.isEmpty() ? 0.0 : QFontMetricsF(small).height();
    const double top = r.center().y() - (line + under) / 2;
    p.drawText(QRectF(r.left(), top, r.width(), line), Qt::AlignRight | Qt::AlignVCenter, value.percent());
    if (!amount.isEmpty()) {
        p.setFont(small);
        p.setPen(theme::readable(theme::current().muted, ground));
        p.drawText(QRectF(r.left(), top + line, r.width(), under), Qt::AlignRight | Qt::AlignVCenter, amount);
    }
    p.restore();
}

// --- ModDps ----------------------------------------------------------------------------------------

ModDps::ModDps(QObject* parent) : QObject(parent) {
    everyModDps().push_back(this);
    // A few threads at low priority: the app's own DPS (the strip, the results panel) comes first.
    pool_.setMaxThreadCount(std::clamp(QThread::idealThreadCount() / 3, 2, 8));
    pool_.setThreadPriority(QThread::LowPriority);
    collectTimer_ = new QTimer(this);
    collectTimer_->setSingleShot(true);
    collectTimer_->setInterval(0);
    connect(collectTimer_, &QTimer::timeout, this, [this] { collect(); });
    pause_ = new QTimer(this);
    pause_->setSingleShot(true);
    pause_->setInterval(kPauseMs);
    connect(pause_, &QTimer::timeout, this, [this] { pump(); });
}

// The jobs use the DPS function: none outlives this. Their results, queued to it, go with it.
ModDps::~ModDps() {
    std::erase(everyModDps(), this);
    pool_.clear();
    pool_.waitForDone();
}

void ModDps::setFunctions(Dps dps, std::function<ModDpsPass()> collect) {
    dps_ = std::move(dps);
    collect_ = std::move(collect);
    cache_.clear();
    refresh();
}

void ModDps::refresh() {
    pass_ = {};
    waiting_.clear();
    if (!active()) return;
    collecting_ = true;
    collectTimer_->start();
    pause_->start();
}

ModDpsValue ModDps::last(const QString& id) const {
    const auto it = last_.find(id);
    return it == last_.end() ? ModDpsValue{} : it->second;
}

bool ModDps::pending() const { return collecting_ || !waiting_.empty() || !running_.empty(); }

bool ModDps::ownShown() { return ownSetting(); }

void ModDps::setOwnShown(bool on) {
    if (on == ownSetting()) return;
    ownSetting() = on;
    if (!QCoreApplication::organizationName().isEmpty()) QSettings().setValue("modDpsOnItem", on);   // not from the self-check
    std::erase_if(everyOwnBox(), [](const QPointer<QCheckBox>& box) { return !box; });
    for (const QPointer<QCheckBox>& box : everyOwnBox()) box->setChecked(on);
    for (ModDps* each : everyModDps()) each->refresh();
}

QCheckBox* ModDps::ownBox() {
    auto* box = new QCheckBox("Affix DPS %");
    box->setObjectName("modDpsOnItem");
    box->setToolTip("Also shows what each mod already on the item adds to the DPS on its own");
    box->setChecked(ownSetting());
    QObject::connect(box, &QCheckBox::toggled, box, [](bool on) { setOwnShown(on); });
    everyOwnBox().emplace_back(box);
    return box;
}

std::function<bool()> ModDps::onScreen(QWidget* row) {
    return [row = QPointer<QWidget>(row)] { return row && !row->visibleRegion().isEmpty(); };
}

std::size_t ModDps::nowKey() const { return hashOf(pass_.key); }

void ModDps::collect() {
    collecting_ = false;
    if (!active()) return;
    if (cache_.size() > kCacheMost) cache_.clear();
    pass_ = collect_();
    if (!ownShown())
        std::erase_if(pass_.asks, [this](const ModDpsAsk& ask) {
            if (!ask.own) return false;
            ModDpsValue none;
            none.hidden = true;
            last_.erase(ask.id);
            ask.show(none);
            return true;
        });
    waiting_.clear();
    const bool now = cache_.contains(nowKey());
    for (std::size_t i = 0; i < pass_.asks.size(); ++i) {
        const ModDpsAsk& ask = pass_.asks[i];
        if (!cache_.contains(hashOf(ask.key))) waiting_.push_back(i);
        if (now && cache_.contains(hashOf(ask.key))) {
            show(ask);
        } else {
            ModDpsValue value = last(ask.id);
            value.old = true;
            ask.show(value);
        }
    }
    if (!pause_->isActive()) pump();
}

// Starts what there is room for, the item as it stands first; one build made each time control is back, so a long
// list never holds the window up.
void ModDps::pump() {
    if (collecting_ || pass_.asks.empty() || static_cast<int>(running_.size()) >= pool_.maxThreadCount()) return;
    if (!cache_.contains(nowKey()) && !running_.contains(nowKey())) {
        launch(nowKey(), pass_.build);
    } else {
        std::erase_if(waiting_, [this](std::size_t i) {
            const std::size_t key = hashOf(pass_.asks[i].key);
            return cache_.contains(key) || running_.contains(key);
        });
        if (waiting_.empty()) return;
        auto next = std::find_if(waiting_.begin(), waiting_.end(), [this](std::size_t i) {
            return pass_.asks[i].onScreen && pass_.asks[i].onScreen();
        });
        if (next == waiting_.end()) next = waiting_.begin();
        const ModDpsAsk& ask = pass_.asks[*next];
        waiting_.erase(next);
        launch(hashOf(ask.key), ask.build);
    }
    QTimer::singleShot(0, this, [this] { pump(); });
}

void ModDps::launch(std::size_t key, const std::function<nlohmann::json()>& build) {
    running_.insert(key);
    nlohmann::json json;
    try {
        json = build();
    } catch (const std::exception&) {
        json = nullptr;
    }
    pool_.start([this, dps = dps_, key, json = std::move(json)] {
        double value = std::numeric_limits<double>::quiet_NaN();
        try {
            if (!json.is_null()) value = dps(json);
        } catch (...) {
        }
        QMetaObject::invokeMethod(this, [this, key, value] { finished(key, value); }, Qt::QueuedConnection);
    });
}

void ModDps::finished(std::size_t key, double dps) {
    running_.erase(key);
    cache_[key] = dps;
    if (cache_.contains(nowKey())) {
        const bool all = key == nowKey();
        for (const ModDpsAsk& ask : pass_.asks)
            if (const std::size_t k = hashOf(ask.key); k == key || (all && cache_.contains(k))) show(ask);
    }
    if (!pause_->isActive()) pump();
}

// Own: what it adds to the build without it. A pick: what it changes the build as it is by.
void ModDps::show(const ModDpsAsk& ask) {
    const double now = cache_[nowKey()], other = cache_[hashOf(ask.key)];
    const double from = ask.own ? other : now, to = ask.own ? now : other;
    ModDpsValue value;
    value.known = true;
    value.amount = to - from;
    if (std::abs(value.amount) <= std::abs(from) * 1e-9) value.amount = 0.0;   // the same lines in another order
    value.change = std::isnan(value.amount) ? value.amount
                   : value.amount == 0.0    ? 0.0
                   : from > 0.0             ? value.amount / from
                                            : std::numeric_limits<double>::infinity();
    last_[ask.id] = value;
    ask.show(value);
}

// --- ModDpsLabel -----------------------------------------------------------------------------------

ModDpsLabel::ModDpsLabel(QWidget* parent) : QLabel(parent) {
    setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    theme::onChange(this, [this] { restyle(); });
}

void ModDpsLabel::setGround(const QColor& ground) {
    ground_ = ground;
    restyle();
}

void ModDpsLabel::setValue(const ModDpsValue& value) {
    if (value.hidden) return clearValue();
    value_ = value;
    const QString amount = std::isinf(value.change) ? QString() : value.amountText();
    setText(amount.isEmpty() ? value.percent() : value.percent() + "\n" + amount);
    restyle();
    if (parentWidget()) show();   // with none yet it would be a window of its own
}

void ModDpsLabel::clearValue() {
    value_ = {};
    clear();
    if (parentWidget()) hide();
}

void ModDpsLabel::restyle() {
    const QColor ground = ground_.isValid() ? ground_ : theme::current().window;
    setStyleSheet(QString("background: transparent; border: none; font-weight: bold; color: %1;").arg(value_.colour(ground).name()));
}

// --- ModDpsDelegate --------------------------------------------------------------------------------

ModDpsDelegate* ModDpsDelegate::on(QAbstractItemView* view) {
    if (auto* made = dynamic_cast<ModDpsDelegate*>(view->itemDelegate())) return made;
    auto* d = new ModDpsDelegate(view);
    d->watch(view);
    return d;
}

void ModDpsDelegate::watch(QAbstractItemView* view) {
    view->setItemDelegate(this);
    view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    if (auto* list = qobject_cast<QListView*>(view)) {
        list->setWordWrap(true);
        list->setResizeMode(QListView::Adjust);
    }
    views_.push_back(view);
}

ModDpsDelegate* ModDpsDelegate::on(QComboBox* box) {
    if (auto* made = dynamic_cast<ModDpsDelegate*>(box->view()->itemDelegate())) return made;
    auto* d = new ModDpsDelegate(box);
    std::vector<QAbstractItemView*> views = {box->view()};
    if (box->completer()) views.push_back(box->completer()->popup());
    for (QAbstractItemView* view : views) {
        d->watch(view);
        view->setMinimumWidth(view->minimumWidth() + kModDpsWidth);
    }
    return d;
}

void ModDpsDelegate::set(const QString& text, const ModDpsValue& value) {
    values_[text] = value;
    for (const auto& view : views_)
        if (view) view->viewport()->update();
}

void ModDpsDelegate::paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    QStyleOptionViewItem text = option;
    text.rect.setRight(option.rect.right() - kModDpsWidth);
    QStyledItemDelegate::paint(p, text, index);
    const auto it = values_.find(index.data(Qt::DisplayRole).toString());
    if (it == values_.end()) return;
    p->save();
    p->setFont(option.font);
    const QRectF column(option.rect.right() - kModDpsWidth, option.rect.top(), kModDpsWidth - 8, option.rect.height());
    // One line where the row has no room for two.
    if (option.rect.height() < QFontMetrics(option.font).height() * 1.9) {
        QFont bold = option.font;
        bold.setBold(true);
        p->setFont(bold);
        p->setPen(it->second.colour(option.palette.base().color()));
        p->drawText(column, Qt::AlignRight | Qt::AlignVCenter, it->second.percent());
    } else {
        paintModDps(*p, column, it->second, option.palette.base().color());
    }
    p->restore();
}

QSize ModDpsDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    QStyleOptionViewItem text = option;
    if (const auto* view = qobject_cast<const QAbstractItemView*>(option.widget)) {
        text.rect.setWidth(std::max(120, view->viewport()->width() - kModDpsWidth));
        text.features |= QStyleOptionViewItem::WrapText;
        return QSize(view->viewport()->width(), QStyledItemDelegate::sizeHint(text, index).height());
    }
    return QStyledItemDelegate::sizeHint(text, index) + QSize(kModDpsWidth, 0);
}
