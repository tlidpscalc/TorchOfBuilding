#include "VersionsDialog.h"

#include "DpsAsk.h"
#include "Theme.h"
#include "VersionChanges.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDate>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

#include <cmath>

namespace {

constexpr int kNameLength = 60, kNoteLength = 2000;
constexpr int kNone = -2;   // no version to compare with

QString qs(const std::string& s) { return QString::fromStdString(s); }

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

QString dateShown(const std::string& iso) {
    const QDate date = QDate::fromString(qs(iso), Qt::ISODate);
    return date.isValid() ? QLocale().toString(date, QLocale::ShortFormat) : QString();
}

} // namespace

// --- Release version / Edit version ---

VersionDialog::VersionDialog(const QString& title, const QString& about, const QString& name, const QString& note, const QString& accept, QWidget* parent)
    : QDialog(parent) {
    setObjectName("versionDialog");
    setWindowTitle(title);
    auto* layout = new QVBoxLayout(this);
    auto* text = new QLabel(about);
    text->setTextFormat(Qt::PlainText);
    text->setWordWrap(true);
    text->setVisible(!about.isEmpty());
    layout->addWidget(text);
    auto* form = new QFormLayout;
    name_ = new QLineEdit(name);
    name_->setObjectName("versionName");
    name_->setMaxLength(kNameLength);
    name_->selectAll();
    form->addRow(tr("Name"), name_);
    note_ = new QPlainTextEdit(note);
    note_->setObjectName("versionNote");
    note_->setTabChangesFocus(true);
    note_->setPlaceholderText(tr("Optional: what changed, what to farm next..."));
    form->addRow(tr("Notes"), note_);
    layout->addLayout(form);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QPushButton* ok = buttons->button(QDialogButtonBox::Ok);
    ok->setText(accept);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(name_, &QLineEdit::textChanged, ok, [ok](const QString& now) { ok->setEnabled(!now.trimmed().isEmpty()); });
    layout->addWidget(buttons);
    resize(460, 300);
}

std::string VersionDialog::name() const { return name_->text().trimmed().toStdString(); }
std::string VersionDialog::note() const { return note_->toPlainText().trimmed().left(kNoteLength).toStdString(); }

// --- Version history ---

VersionHistory::VersionHistory(Window window, QWidget* parent) : QDialog(parent), window_(std::move(window)) {
    setObjectName("versionHistory");
    setWindowTitle(tr("Compare build snapshots"));
    auto* layout = new QVBoxLayout(this);
    auto* split = new QSplitter;
    split->setChildrenCollapsible(false);
    layout->addWidget(split, 1);

    auto* left = new QWidget;
    auto* list = new QVBoxLayout(left);
    list->setContentsMargins(0, 0, 0, 0);
    table_ = new QTableWidget(0, 4);
    table_->setObjectName("versionTable");
    table_->setHorizontalHeaderLabels({tr("Snapshot"), tr("Created"), tr("Level"), tr("Full DPS")});
    table_->horizontalHeaderItem(3)->setToolTip(tr("As the app showed it when the snapshot was created"));
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int col : {1, 2, 3}) table_->horizontalHeader()->setSectionResizeMode(col, QHeaderView::ResizeToContents);
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list->addWidget(table_, 1);
    note_ = new QLabel;
    note_->setObjectName("versionNoteShown");
    note_->setTextFormat(Qt::PlainText);   // another player's words
    note_->setWordWrap(true);
    note_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    note_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* noteArea = new QScrollArea;
    noteArea->setWidget(note_);
    noteArea->setWidgetResizable(true);
    noteArea->setMaximumHeight(130);
    list->addWidget(noteArea);
    split->addWidget(left);

    auto* right = new QWidget;
    auto* compare = new QVBoxLayout(right);
    compare->setContentsMargins(0, 0, 0, 0);
    auto* pick = new QHBoxLayout;
    pick->addWidget(new QLabel(tr("What changed since")));
    against_ = new QComboBox;
    against_->setObjectName("versionAgainst");
    pick->addWidget(against_, 1);
    compare->addLayout(pick);
    dps_ = new QLabel;
    dps_->setObjectName("versionDps");
    dps_->setToolTip(tr("Both worked out now, by this version of the app, so the two can be compared"));
    compare->addWidget(dps_);
    changes_ = new VersionChanges(window_.sources);
    auto* area = new QScrollArea;
    area->setWidget(changes_);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    compare->addWidget(area, 1);
    split->addWidget(right);
    split->setStretchFactor(1, 1);
    split->setSizes({360, 920});

    auto* row = new QHBoxLayout;
    auto button = [&](const char* key, const QString& text, const QString& tip, std::function<void()> run) {
        auto* b = new QPushButton(text);
        b->setObjectName(key);
        b->setToolTip(tip);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, std::move(run));
        buttons_[key] = b;
        row->addWidget(b);
    };
    button("versionView", tr("View"), tr("Look at this snapshot in the whole app; your build waits and comes back as you left it"), [this] { window_.view(selected()); });
    button("versionRestore", tr("Continue from it"), tr("Make this snapshot the current build, to play on from there (one Undo step)"), [this] { window_.restore(selected()); });
    button("versionEdit", tr("Edit..."), tr("Change its name or notes"), [this] { edit(); });
    button("versionDelete", tr("Delete"), tr("Take this snapshot out of the list; the others stay as they are"), [this] { remove(); });
    row->addStretch(1);
    button("versionRelease", tr("Create build snapshot..."), tr("Keep the build as it is now as a new snapshot"), [this] { window_.release(); });
    button("versionClose", tr("Close"), {}, [this] { accept(); });
    layout->addLayout(row);

    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] { showSelected(); });
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this] {
        if (buttons_["versionView"]->isEnabled()) window_.view(selected());
    });
    connect(against_, &QComboBox::activated, this, [this] { showComparison(); });
    theme::onChange(this, [this] { showComparison(); });
    resize(QSize(1320, 860).boundedTo(parent && parent->screen() ? parent->screen()->availableSize() - QSize(40, 60) : QSize(1320, 860)));
    refresh();
}

int VersionHistory::selected() const {
    const auto rows = table_->selectionModel()->selectedRows();
    return rows.isEmpty() ? kNow : table_->item(rows.first().row(), 0)->data(Qt::UserRole).toInt();
}

void VersionHistory::select(int version) {
    for (int r = 0; r < table_->rowCount(); ++r)
        if (table_->item(r, 0)->data(Qt::UserRole).toInt() == version) table_->selectRow(r);
}

void VersionHistory::compare(int version) {
    select(version > 0 ? version : kNow);
    if (version == 0) compareWith(0);
}

QString VersionHistory::nameOf(int version) const {
    if (version == kNow) return tr("The build as it is now");
    const auto list = tob::versionList(window_.versions());
    return version < static_cast<int>(list.size()) ? qs(list[version].name).simplified().left(kNameLength) : QString();
}

void VersionHistory::refresh() {
    const int keep = selected();
    const auto list = tob::versionList(window_.versions());
    {
        const QSignalBlocker block(table_);
        table_->setRowCount(static_cast<int>(list.size()) + 1);
        auto cell = [this](int row, int col, const QString& text) {
            auto* item = new QTableWidgetItem(text);
            table_->setItem(row, col, item);
            return item;
        };
        QTableWidgetItem* now = cell(0, 0, nameOf(kNow));
        now->setData(Qt::UserRole, kNow);
        QFont bold = now->font();
        bold.setBold(true);
        now->setFont(bold);
        cell(0, 1, list.empty() || window_.changed() ? QString() : tr("The newest"));
        const nlohmann::json& build = window_.build();
        const auto level = build.find("character_level");
        cell(0, 2, level != build.end() && level->is_number() ? QString::number(level->get<int>()) : QString());
        const double dps = dpsOf(build);
        cell(0, 3, std::isfinite(dps) && dps > 0 ? shortDps(dps) : QString());
        for (int i = 0; i < static_cast<int>(list.size()); ++i) {
            const int row = static_cast<int>(list.size()) - i;
            cell(row, 0, nameOf(i))->setData(Qt::UserRole, i);
            const auto build = tob::versionBuild(window_.versions(), i);
            const QString season = build ? window_.season(*build) : QString();
            cell(row, 1, dateShown(list[i].date) + (season.isEmpty() ? QString() : " (" + season + ")"));
            cell(row, 2, list[i].level > 0 ? QString::number(list[i].level) : QString());
            cell(row, 3, list[i].dps && *list[i].dps > 0 ? shortDps(*list[i].dps) : QString());
        }
        table_->clearSelection();
        select(keep < static_cast<int>(list.size()) ? keep : kNow);
    }
    showSelected();
}

void VersionHistory::showSelected() {
    const int version = selected();
    const auto list = tob::versionList(window_.versions());
    const bool released = version != kNow && version < static_cast<int>(list.size());
    for (const char* key : {"versionView", "versionRestore"}) buttons_[key]->setEnabled(released && buildOf(version).has_value());
    for (const char* key : {"versionEdit", "versionDelete"}) buttons_[key]->setEnabled(released);
    note_->setText(released ? qs(list[version].note).left(kNoteLength)
                   : list.empty() ? tr("No snapshot yet. Create build snapshot keeps the build as it is now under a name; play on and create another, and your share codes carry them all.")
                                  : QString());
    against_->clear();
    for (int i = static_cast<int>(list.size()) - 1; i >= 0; --i)
        if (i != version) against_->addItem(nameOf(i), i);
    if (released) against_->addItem(nameOf(kNow), kNow);
    compareWith(version == kNow ? static_cast<int>(list.size()) - 1 : version > 0 ? version - 1 : kNone);
}

void VersionHistory::compareWith(int version) {
    against_->setCurrentIndex(against_->findData(version));   // none for the first version, until another is picked
    showComparison();
}

std::optional<nlohmann::json> VersionHistory::buildOf(int version) const {
    if (version == kNow) return window_.build();
    auto build = tob::versionBuild(window_.versions(), version);
    if (build) window_.updateNames(*build);
    return build;
}

double VersionHistory::dpsOf(const nlohmann::json& build) {
    const std::size_t key = std::hash<std::string>{}(build.dump());
    if (const auto it = known_.find(key); it != known_.end()) return it->second;
    return known_[key] = window_.dps(build);
}

void VersionHistory::showComparison() {
    const int version = selected();
    dps_->clear();
    if (against_->currentIndex() < 0) {
        changes_->showNote(window_.versions().empty() ? QString() : tr("The first snapshot: pick another to compare it with."));
        return;
    }
    const int other = against_->currentData().toInt();
    const auto before = buildOf(other), after = buildOf(version);
    if (!before || !after) {
        changes_->showNote(tr("\"%1\" cannot be read.").arg(nameOf(before ? version : other)));
        return;
    }
    const double was = dpsOf(*before), now = dpsOf(*after);
    if (std::isfinite(was) && std::isfinite(now) && (was > 0 || now > 0))
        dps_->setText(tr("Full DPS: %1").arg(shortDps(was) + "&nbsp;" + VersionChanges::arrowHtml() + "&nbsp;<b>" + shortDps(now) + "</b>" + (was > 0 ? " &nbsp;" + dpsChangeHtml(now / was - 1.0) : QString())));
    changes_->showChanges(*before, *after);
}

QString VersionHistory::comparison() const { return dps_->text() + "\n" + changes_->described(); }

void VersionHistory::edit() {
    const int version = selected();
    const auto list = tob::versionList(window_.versions());
    if (version < 0 || version >= static_cast<int>(list.size())) return;
    VersionDialog dialog(tr("Edit snapshot"), {}, nameOf(version), qs(list[version].note), tr("Save"), this);
    if (dialog.exec() == QDialog::Accepted) window_.setVersions(tob::editVersion(window_.versions(), version, dialog.name(), dialog.note()));
}

void VersionHistory::remove() {
    const int version = selected();
    if (version < 0) return;
    QMessageBox box(QMessageBox::Question, tr("Delete snapshot"), tr("Delete the snapshot \"%1\"? Undo does not bring it back.").arg(nameOf(version)),
                    QMessageBox::Yes | QMessageBox::No, this);
    box.setTextFormat(Qt::PlainText);   // the name may be another player's
    if (box.exec() == QMessageBox::Yes)
        window_.setVersions(tob::removeVersion(window_.versions(), version));
}
