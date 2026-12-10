#pragma once

#include <QLabel>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStyledItemDelegate>
#include <QThreadPool>

#include <nlohmann/json.hpp>

#include <cstddef>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

class QAbstractItemView;
class QCheckBox;
class QComboBox;
class QPainter;
class QTimer;

// The crafting windows' DPS value beside each mod (owner, 2026-12-10): a mod on the item shows what it adds on its own
// (the build's DPS as it is against the DPS without only that mod), a mod in a list the change from picking it (what it
// would replace, when it replaces one, is in the DPS it is compared with). They follow the item as it is crafted.

struct ModDpsValue {
    bool known = false;
    bool hidden = false;    // a mod on the item, with "Affix DPS %" unticked: show nothing
    bool old = false;       // of the item before its last edit: shown greyed until the new one is in
    double change = 0.0;    // 0.011 is +1.10%; infinite from a DPS of 0
    double amount = 0.0;    // the same in DPS
    QString percent() const;       // "+1.10%", "…" while it is worked out, "–" when it cannot be
    QString amountText() const;    // "+43.1B"; empty for none
    QColor colour(const QColor& ground) const;   // gain, loss or muted, readable on ground
    QString tip(bool own) const;   // "This mod on its own: +1.10% DPS (+43.1B)"
};

inline constexpr int kModDpsWidth = 92;   // the values' column
// The value in two lines, right-aligned in r: the percentage, and under it the DPS.
void paintModDps(QPainter& p, const QRectF& r, const ModDpsValue& value, const QColor& ground);

// What one value needs. key names its build: the same key means the same DPS.
struct ModDpsAsk {
    QString id;                              // its place in the window; its last value stays up while a new one is worked out
    bool own = false;                        // on the item now (its build is the one without it)
    std::string key;
    std::function<nlohmann::json()> build;   // run on the window's thread, when its turn comes
    std::function<void(const ModDpsValue&)> show;
    std::function<bool()> onScreen;          // those on screen are worked out first
};
// Every value the window shows now, against the build with the item as it stands.
struct ModDpsPass {
    std::string key;
    std::function<nlohmann::json()> build;
    std::vector<ModDpsAsk> asks;
};

// Works a window's values out on worker threads with the main window's DPS function, the ones on screen first, and
// keeps them by key. refresh() after every edit and whenever the window rebuilds its rows: it drops what is waiting,
// and once control is back collects the window's values, shows those known at once (the others' last, greyed) and,
// after a short pause in the editing, works out the rest.
class ModDps : public QObject {
public:
    using Dps = std::function<double(const nlohmann::json&)>;
    explicit ModDps(QObject* parent);
    ~ModDps() override;

    void setFunctions(Dps dps, std::function<ModDpsPass()> collect);   // dps: run on worker threads
    bool active() const { return dps_ && collect_; }
    void refresh();
    ModDpsValue last(const QString& id) const;   // what that place shows (unknown: nothing yet)
    bool pending() const;                        // a value is still to come
    const std::map<QString, ModDpsValue>& values() const { return last_; }

    // "Affix DPS %" (owner, 2026-12-10): the values of the mods on the item itself, beside those of the lists. Off at
    // first; one setting for every crafting window, kept between runs.
    static bool ownShown();
    static void setOwnShown(bool on);
    static QCheckBox* ownBox();   // its check box, a new one for each window

    // "on screen" for a row, and for a list's item.
    static std::function<bool()> onScreen(QWidget* row);

private:
    void collect();
    void pump();
    void launch(std::size_t key, const std::function<nlohmann::json()>& build);
    void finished(std::size_t key, double dps);
    void show(const ModDpsAsk& ask);
    std::size_t nowKey() const;

    Dps dps_;
    std::function<ModDpsPass()> collect_;
    ModDpsPass pass_;
    std::vector<std::size_t> waiting_;         // places in pass_.asks
    std::map<std::size_t, double> cache_;      // DPS by key
    std::set<std::size_t> running_;
    std::map<QString, ModDpsValue> last_;
    QTimer* collectTimer_;
    QTimer* pause_;
    QThreadPool pool_;
    bool collecting_ = false;                  // asked for, not collected yet
};

// The value beside a line that is not a board row: "+1.10%", its DPS as the tooltip.
class ModDpsLabel : public QLabel {
public:
    explicit ModDpsLabel(QWidget* parent = nullptr);
    void setGround(const QColor& ground);   // the colour it lies on, when it is not the window's
    void setValue(const ModDpsValue& value);
    void clearValue();

private:
    void restyle();
    ModDpsValue value_;
    QColor ground_;
};

// Draws each entry's value in a column on the right of a list, or of a drop-down's list, by the entry's text.
class ModDpsDelegate : public QStyledItemDelegate {
public:
    explicit ModDpsDelegate(QObject* parent) : QStyledItemDelegate(parent) {}
    static ModDpsDelegate* on(QAbstractItemView* view);   // the view's, given one the first time
    // Long entries wrap, so the column is always in sight.
    static ModDpsDelegate* on(QComboBox* box);            // a drop-down's list (and a searchable one's matches)
    void set(const QString& text, const ModDpsValue& value);

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

private:
    std::map<QString, ModDpsValue> values_;
    void watch(QAbstractItemView* view);
    std::vector<QPointer<QAbstractItemView>> views_;
};
