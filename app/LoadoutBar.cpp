#include "LoadoutBar.h"

#include "DpsAsk.h"

#include "tob/Loadouts.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QCoreApplication>
#include <QFont>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardItemModel>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>
#include <thread>

namespace {

// What a row of the drop-down is (kKind) and which one of its kind (the row's own data).
enum Kind { kHeading, kVersion, kVersionLoadout, kLoadout, kEdit };
constexpr int kKind = Qt::UserRole + 1;

// A version's name as a row shows it: another player's may be long or hold line breaks.
QString rowName(const QString& name) {
    const QString line = name.simplified();
    return line.size() > 40 ? line.left(39) + QChar(0x2026) : line;
}

// 7.941e12 -> "7.94T" (as the results panel shows DPS).
QString shortDps(double v) {
    static const char* kSuffix[] = {"", "K", "M", "B", "T", "Qa", "Qi"};
    int k = 0;
    while (std::abs(v) >= 1000.0 && k < 6) {
        v /= 1000.0;
        ++k;
    }
    return QString::number(v, 'f', k == 0 ? 0 : 2) + kSuffix[k];
}

// What differs between two loadouts (tob::loadoutDifferences: "2 gear", "talents"), in the app's language.
QString names(const std::vector<std::string>& parts) {
    static const char* const kParts[] = {
        QT_TRANSLATE_NOOP("LoadoutDialog", "gear"), QT_TRANSLATE_NOOP("LoadoutDialog", "memory"), QT_TRANSLATE_NOOP("LoadoutDialog", "memories"),
        QT_TRANSLATE_NOOP("LoadoutDialog", "slate"), QT_TRANSLATE_NOOP("LoadoutDialog", "slates"), QT_TRANSLATE_NOOP("LoadoutDialog", "hero"),
        QT_TRANSLATE_NOOP("LoadoutDialog", "traits"), QT_TRANSLATE_NOOP("LoadoutDialog", "talents"),
        QT_TRANSLATE_NOOP("LoadoutDialog", "Pactspirits"), QT_TRANSLATE_NOOP("LoadoutDialog", "follower"),
        QT_TRANSLATE_NOOP("LoadoutDialog", "skills"), QT_TRANSLATE_NOOP("LoadoutDialog", "Config"),
    };
    QStringList out;
    for (const auto& p : parts) {
        const std::size_t digits = p.find_first_not_of("0123456789");
        const std::string count = digits != std::string::npos && digits > 0 && p[digits] == ' ' ? p.substr(0, digits + 1) : std::string();
        QString word = QString::fromStdString(p.substr(count.size()));
        for (const char* known : kParts)
            if (word == known) word = LoadoutDialog::tr(known);
        out << QString::fromStdString(count) + word;
    }
    return out.join(", ");
}

// The first loadout's name until it is renamed, in the app's language; the player's own names as they are.
QString shownName(const std::string& name) { return name == "Default" ? LoadoutBar::tr("Default") : QString::fromStdString(name); }

} // namespace

LoadoutBar::LoadoutBar(QWidget* parent) : QWidget(parent) {
    auto* all = new QVBoxLayout(this);
    all->setContentsMargins(4, 4, 4, 2);
    auto* row = new QHBoxLayout;
    all->addLayout(row);
    auto* label = new QLabel(tr("Build Loadouts / Snapshots"));
    QFont f = label->font();
    f.setBold(true);
    label->setFont(f);
    row->addWidget(label);
    picker_ = new QComboBox;
    picker_->setObjectName("loadoutPicker");
    picker_->setToolTip(tr("Variations of this build to compare: each wears and picks its own gear, slates, Pactspirits, "
                        "talents, follower, hero, skills and Config, while the inventories stay shared, so a switch never "
                        "deletes anything (Ctrl+Tab: the next one, Ctrl+1 to Ctrl+9: that one; Undo takes a switch back)") + "\n\n" +
                        tr("Snapshots of this build are listed first. Picking one shows it, read-only, while your build waits; pick a loadout to go back."));
    row->addWidget(picker_, 1);
    connect(picker_, &QComboBox::activated, this, [this](int i) {
        const int index = picker_->itemData(i).toInt();
        const int kind = picker_->itemData(i, kKind).toInt();
        if (kind != kLoadout || viewing_ >= 0) fill();   // the drop-down shows what is on screen until that changes
        if (kind == kEdit) openEditor();
        else if (kind == kVersion && index != viewing_) emit versionPicked(index);
        else if (kind == kVersionLoadout) switchTo(index);
        else if (kind == kLoadout) goTo(index);
    });
    versionButtons_ = new QWidget;
    auto* grid = new QGridLayout(versionButtons_);
    grid->setContentsMargins(0, 2, 0, 2);
    const auto button = [&](const char* name, const QString& text, const QString& tip, int r, int c, int span, void (LoadoutBar::*asked)()) {
        auto* b = new QPushButton(text);
        b->setObjectName(name);
        b->setToolTip(tip);
        connect(b, &QPushButton::clicked, this, asked);
        grid->addWidget(b, r, c, 1, span);
    };
    button("versionCopy", tr("Copy to new build loadout"), tr("Adds this snapshot to your build as a loadout of its own, to change as you like (one Undo step)"), 0, 0, 1,
           &LoadoutBar::copyVersionAsked);
    button("versionCompare", tr("Compare build snapshots"), tr("Opens the list of snapshots on what this one changed"), 0, 1, 1, &LoadoutBar::compareVersionAsked);
    button("versionFile", tr("Create new build file with this snapshot"), tr("Saves this snapshot as a build file of its own; your build stays as it is"), 1, 0, 2,
           &LoadoutBar::saveVersionAsked);
    versionButtons_->hide();
    all->addWidget(versionButtons_);
    timer_ = new QTimer(this);
    timer_->setSingleShot(true);
    timer_->setInterval(500);   // a pause in editing before the loadouts' DPS are worked out again
    connect(timer_, &QTimer::timeout, this, &LoadoutBar::startDps);
    fill();
}

LoadoutBar::~LoadoutBar() {
    if (job_.valid()) job_.wait();   // its queued result is dropped with the bar
}

void LoadoutBar::setBuild(const nlohmann::json& build) {
    const std::size_t key = std::hash<std::string>{}(build.dump());
    if (key == buildKey_) return;
    build_ = build;
    buildKey_ = key;
    keys_.clear();
    fill();
    if (dps_) timer_->start();
    emit refreshed();
}

void LoadoutBar::setVersions(std::vector<Version> versions, int viewing, const nlohmann::json& own) {
    const auto byName = [this] {
        std::map<std::string, double> out;
        const auto list = tob::loadoutNames(build_);
        const auto known = dps();
        for (std::size_t i = 0; i < list.size(); ++i)
            if (known[i]) out[list[i]] = *known[i];
        return out;
    };
    // A version's loadouts are mostly named as the build's: the figures of one never stand in for the other's.
    if (own_.is_null() && !own.is_null()) {
        ownByName_ = byName();
        lastByName_.clear();
    } else if (!own_.is_null() && own.is_null()) {
        lastByName_ = std::move(ownByName_);
        ownByName_.clear();
    } else if (viewing != viewing_) {
        lastByName_.clear();
    }
    versions_ = std::move(versions);
    viewing_ = viewing;
    own_ = own;
    versionButtons_->setVisible(viewing_ >= 0);
    fill();
}

void LoadoutBar::goTo(int index) {
    if (index < 0 || index >= static_cast<int>(tob::loadoutNames(viewing_ >= 0 ? own_ : build_).size())) return;
    if (viewing_ >= 0) emit ownPicked(index);
    else switchTo(index);
}

void LoadoutBar::setStale() {
    timer_->stop();
    buildKey_ = 0;
    keys_.clear();
    lastByName_.clear();
    fill();
    emit refreshed();
}

int LoadoutBar::count() const { return static_cast<int>(tob::loadoutNames(build_).size()); }
int LoadoutBar::active() const { return tob::activeLoadout(build_); }

std::vector<std::optional<double>> LoadoutBar::dps() const {
    std::vector<std::optional<double>> out(count());
    if (keys_.size() != out.size()) {   // being worked out: the last figures, by name
        const auto list = tob::loadoutNames(build_);
        for (std::size_t i = 0; i < out.size(); ++i)
            if (auto it = lastByName_.find(list[i]); it != lastByName_.end()) out[i] = it->second;
        return out;
    }
    for (std::size_t i = 0; i < out.size(); ++i)
        if (auto it = cache_.find(keys_[i]); it != cache_.end()) out[i] = it->second;
    return out;
}

void LoadoutBar::waitForJob() {
    if (job_.valid()) job_.wait();
}

void LoadoutBar::waitForDps() {
    if (!dps_) return;
    if (timer_->isActive()) {
        timer_->stop();
        startDps();
    }
    while (running_ || keys_.size() != static_cast<std::size_t>(count())) {
        if (job_.valid()) job_.wait();
        QCoreApplication::processEvents();
        if (!running_ && keys_.size() != static_cast<std::size_t>(count())) startDps();
    }
}

// Every loadout's Full DPS on a worker thread, those already known (by their build's text) taken from the cache.
void LoadoutBar::startDps() {
    if (!dps_ || running_) return;
    running_ = true;
    jobKey_ = buildKey_;
    if (job_.valid()) job_.wait();
    job_ = std::async(std::launch::async, [this, dps = dps_, build = build_, known = cache_, key = buildKey_] {
        std::vector<std::size_t> keys;
        std::map<std::size_t, double> found;
        const int n = static_cast<int>(tob::loadoutNames(build).size());
        for (int i = 0; i < n; ++i) {
            const nlohmann::json b = tob::loadoutBuild(build, i);
            const std::size_t k = std::hash<std::string>{}(b.dump());
            keys.push_back(k);
            if (!known.contains(k) && !found.contains(k)) found[k] = dps(b);
        }
        QMetaObject::invokeMethod(this, [this, key, keys = std::move(keys), found = std::move(found)] {
            running_ = false;
            for (const auto& [k, v] : found) cache_[k] = v;
            if (key != buildKey_) {   // edited meanwhile: once more for the build as it is now
                if (buildKey_) startDps();   // 0: out of date, and not asked for (setStale)
                return;
            }
            keys_ = keys;
            lastByName_.clear();
            const auto list = tob::loadoutNames(build_);
            for (std::size_t i = 0; i < keys_.size() && i < list.size(); ++i) lastByName_[list[i]] = cache_[keys_[i]];
            fill();
            emit refreshed();
        }, Qt::QueuedConnection);
    });
}

void LoadoutBar::fill() {
    const QSignalBlocker block(picker_);
    picker_->clear();
    const bool viewing = viewing_ >= 0;
    int current = 0;
    const auto add = [this](QString text, const std::optional<double>& dps, int index, Kind kind) {
        if (dps && std::isfinite(*dps)) text += "  -  " + shortDps(*dps);
        picker_->addItem(text, index);
        picker_->setItemData(picker_->count() - 1, kind, kKind);
        return picker_->count() - 1;
    };
    const auto off = [this](int row) { qobject_cast<QStandardItemModel*>(picker_->model())->item(row)->setEnabled(false); };
    const auto heading = [&](const QString& text) {
        const int row = add(text, {}, -1, kHeading);
        QFont f = picker_->font();
        f.setBold(true);
        picker_->setItemData(row, f, Qt::FontRole);
        off(row);
    };
    const auto list = tob::loadoutNames(build_);
    const auto known = dps();
    if (!versions_.empty()) {
        heading(tr("Snapshots (read-only)"));
        for (int v = 0; v < static_cast<int>(versions_.size()); ++v) {
            const QString name = rowName(versions_[v].name);
            if (v != viewing_) {
                add(name, versions_[v].dps, v, kVersion);
            } else if (list.size() < 2) {
                current = add(name, known.empty() || !known[0] ? versions_[v].dps : known[0], v, kVersion);
            } else {   // the one on screen: each of its loadouts
                for (int i = 0; i < static_cast<int>(list.size()); ++i) {
                    const int row = add(name + ": " + shownName(list[i]), known[i], i, kVersionLoadout);
                    if (i == active()) current = row;
                }
            }
        }
        picker_->insertSeparator(picker_->count());
        heading(tr("Build Loadouts"));
    }
    const auto own = viewing ? tob::loadoutNames(own_) : list;
    for (int i = 0; i < static_cast<int>(own.size()); ++i) {
        std::optional<double> value = viewing ? std::nullopt : known[i];
        if (const auto it = ownByName_.find(own[i]); viewing && it != ownByName_.end()) value = it->second;
        const int row = add(shownName(own[i]), value, i, kLoadout);
        if (!viewing && i == active()) current = row;
    }
    picker_->insertSeparator(picker_->count());
    const int edit = add(tr("Edit Loadouts..."), {}, -1, kEdit);
    if (viewing) off(edit);
    picker_->setCurrentIndex(current);
}

void LoadoutBar::request(nlohmann::json build) {
    if (build == build_) return;
    emit changeRequested(build);
}

const nlohmann::json& LoadoutBar::current() {
    emit wantsBuild();
    return build_;
}

void LoadoutBar::switchTo(int index) { request(tob::switchLoadout(current(), index)); }

void LoadoutBar::cycle(int step) {
    if (viewing_ >= 0) return goTo(tob::activeLoadout(own_));   // back to the build first
    current();
    const int n = count();
    if (n > 1) switchTo(((active() + step) % n + n) % n);
}

void LoadoutBar::addNew(bool copy) {
    const nlohmann::json& b = current();
    request(tob::addLoadout(b, copy ? tob::loadoutNames(b)[tob::activeLoadout(b)] + " copy" : "Loadout", copy));
}

void LoadoutBar::duplicate(int index) { request(tob::duplicateLoadout(current(), index)); }
void LoadoutBar::rename(int index, const QString& name) {
    request(tob::renameLoadout(current(), index, name.trimmed().toStdString()));
}
void LoadoutBar::remove(int index) { request(tob::removeLoadout(current(), index)); }
void LoadoutBar::move(int from, int to) { request(tob::moveLoadout(current(), from, to)); }

LoadoutDialog* LoadoutBar::openEditor() {
    current();   // the build as it is now, worked out also with Auto-update DPS off
    if (!dialog_) dialog_ = new LoadoutDialog(this, window());
    dialog_->refresh();
    dialog_->open();
    dialog_->raise();
    return dialog_;
}

// --- Edit Loadouts ---

LoadoutDialog::LoadoutDialog(LoadoutBar* bar, QWidget* parent) : QDialog(parent), bar_(bar) {
    setWindowTitle(tr("Edit Loadouts"));
    setObjectName("loadoutDialog");
    resize(820, 360);
    auto* layout = new QHBoxLayout(this);
    table_ = new QTableWidget(0, 4);
    table_->setHorizontalHeaderLabels({tr("Loadout"), tr("Full DPS"), tr("Vs active"), tr("Differs from the active one")});
    table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    for (int col : {0, 1, 2}) table_->horizontalHeader()->setSectionResizeMode(col, QHeaderView::ResizeToContents);
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    table_->setWordWrap(true);
    layout->addWidget(table_, 1);
    connect(table_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) {
        if (filling_ || item->column() != 0) return;
        bar_->rename(item->row(), item->text());
    });
    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] {
        const int row = selected();
        const int n = table_->rowCount();
        buttons_["Switch To"]->setEnabled(row >= 0 && row != bar_->active());
        buttons_["Delete"]->setEnabled(row >= 0 && n > 1);
        buttons_["Move Up"]->setEnabled(row > 0);
        buttons_["Move Down"]->setEnabled(row >= 0 && row < n - 1);
        for (const char* k : {"Duplicate", "Rename"}) buttons_[k]->setEnabled(row >= 0);
    });
    auto* side = new QVBoxLayout;
    const std::pair<const char*, const char*> buttons[] = {
        {QT_TR_NOOP("Switch To"), QT_TR_NOOP("Wear and pick what this loadout does")},
        {QT_TR_NOOP("New Copy"), QT_TR_NOOP("A new loadout with what the active one wears and picks, made active")},
        {QT_TR_NOOP("New Empty"), QT_TR_NOOP("A new loadout with the active one's hero and nothing worn or picked, made active (the slates go to "
                      "the inventory)")},
        {QT_TR_NOOP("Duplicate"), QT_TR_NOOP("A copy of the selected loadout, put after it")},
        {QT_TR_NOOP("Rename"), QT_TR_NOOP("Rename the selected loadout (or double-click its name)")},
        {QT_TR_NOOP("Delete"), QT_TR_NOOP("Delete the selected loadout: its gear, memories, slates and prisms stay in the inventories (Undo "
                   "brings it back)")},
        {QT_TR_NOOP("Move Up"), QT_TR_NOOP("Move the selected loadout up the list")},
        {QT_TR_NOOP("Move Down"), QT_TR_NOOP("Move the selected loadout down the list")},
    };
    for (const auto& [name, tip] : buttons) {
        auto* b = new QPushButton(tr(name));
        b->setToolTip(tr(tip));
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, [this, name] { act(name); });
        buttons_[name] = b;
        side->addWidget(b);
    }
    side->addStretch(1);
    auto* close = new QPushButton(tr("Close"));
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    side->addWidget(close);
    layout->addLayout(side);
    connect(bar_, &LoadoutBar::refreshed, this, [this] {
        if (isVisible()) refresh();
    });
}

int LoadoutDialog::selected() const {
    const auto rows = table_->selectionModel()->selectedRows();
    return rows.isEmpty() ? -1 : rows.first().row();
}

void LoadoutDialog::refresh() {
    const QSignalBlocker block(table_);
    filling_ = true;
    const int keep = selected();
    const nlohmann::json& build = bar_->build();
    const auto list = tob::loadoutNames(build);
    const int active = tob::activeLoadout(build);
    const auto dps = bar_->dps();
    const std::optional<double> base = active < static_cast<int>(dps.size()) ? dps[active] : std::nullopt;
    table_->setRowCount(static_cast<int>(list.size()));
    for (int i = 0; i < static_cast<int>(list.size()); ++i) {
        auto* name = new QTableWidgetItem(shownName(list[i]));
        QFont f = name->font();
        f.setBold(i == active);
        name->setFont(f);
        name->setToolTip(i == active ? tr("The active loadout") : tr("Double-click to rename"));
        table_->setItem(i, 0, name);
        auto cell = [this, i](int col, const QString& text, const QString& colour = {}) {
            auto* item = new QTableWidgetItem(text);
            item->setFlags(item->flags() & ~Qt::ItemIsEditable);
            if (!colour.isEmpty()) item->setForeground(QColor(colour));
            table_->setItem(i, col, item);
        };
        const bool known = i < static_cast<int>(dps.size()) && dps[i];
        cell(1, !known ? "..." : std::isfinite(*dps[i]) ? shortDps(*dps[i]) : tr("Failed"));
        QString change, colour;
        if (i == active) change = tr("Active");
        else if (known && base && *base > 0 && std::isfinite(*dps[i])) {
            const double c = *dps[i] / *base - 1.0;
            change = dpsPercent(c) + "  (" + (*dps[i] >= *base ? "+" : "-") + shortDps(std::abs(*dps[i] - *base)) + ")";
            colour = dpsColourName(c);
        }
        cell(2, change, colour);
        const auto diff = i == active ? std::vector<std::string>{} : tob::loadoutDifferences(build, active, i);
        cell(3, i == active ? QString() : diff.empty() ? tr("The same") : names(diff));
    }
    table_->resizeRowsToContents();
    const int row = keep >= 0 && keep < table_->rowCount() ? keep : active;
    table_->selectRow(row);
    filling_ = false;
    emit table_->itemSelectionChanged();
}

void LoadoutDialog::act(const QString& what) {
    const int row = selected();
    if (what == "New Copy") bar_->addNew(true);
    else if (what == "New Empty") bar_->addNew(false);
    if (row < 0) return;
    if (what == "Switch To") bar_->switchTo(row);
    else if (what == "Duplicate") bar_->duplicate(row);
    else if (what == "Rename") table_->editItem(table_->item(row, 0));
    else if (what == "Move Up") {
        bar_->move(row, row - 1);
        table_->selectRow(row - 1);
    } else if (what == "Move Down") {
        bar_->move(row, row + 1);
        table_->selectRow(row + 1);
    } else if (what == "Delete") {
        const QString name = table_->item(row, 0)->text();
        if (QMessageBox::question(this, tr("Delete loadout"),
                                  tr("Delete the loadout \"%1\"? Its gear, memories, slates and prisms stay in the "
                                     "inventories; Undo brings the loadout back.").arg(name)) == QMessageBox::Yes)
            bar_->remove(row);
    }
}
