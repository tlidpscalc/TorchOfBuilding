// The window check's versions area: releasing the build, the history with what changed, looking at a version while the
// build waits, and what Save, the autosave and the share codes carry. Dev: TOB_VERSIONS_SHOT=<folder> saves pictures.
#include "window_check.h"

#include "BuildBrowser.h"
#include "LoadoutBar.h"
#include "MainWindow.h"
#include "Preferences.h"
#include "ShareCode.h"
#include "SkillCard.h"
#include "VersionsDialog.h"
#include "tob/Loadouts.h"
#include "tob/Versions.h"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QEnterEvent>
#include <QDir>
#include <QFile>
#include <QGraphicsEffect>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QPointer>
#include <QRegularExpression>
#include <QScrollBar>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QToolBar>

#include <set>

namespace {

using windowcheck::Run;

void press(const QWidget& in, const char* name) {
    if (auto* b = in.findChild<QPushButton*>(name)) b->click();
    QApplication::processEvents();
}

// Answers the window that the next step opens and waits on.
template <class Dialog, class Answer>
void answer(MainWindow& w, Answer with) {
    QTimer::singleShot(0, &w, [with] {
        for (QWidget* top : QApplication::topLevelWidgets())
            if (auto* d = qobject_cast<Dialog*>(top); d && d->isVisible()) return with(*d);
    });
}

void shot(QWidget& widget, const char* name) {
    const QString dir = qEnvironmentVariable("TOB_VERSIONS_SHOT");
    if (dir.isEmpty()) return;
    windowcheck::wait(300);
    widget.grab().save(QDir(dir).filePath(QString(name) + ".png"));
}

void release(MainWindow& w, const QString& name, const QString& note) {
    answer<VersionDialog>(w, [=](VersionDialog& d) {
        d.findChild<QLineEdit*>("versionName")->setText(name);
        d.findChild<QPlainTextEdit*>("versionNote")->setPlainText(note);
        shot(d, "release");
        d.accept();
    });
    w.findChild<QAction*>("releaseVersion")->trigger();
}

nlohmann::json copied(MainWindow& w, const char* action) {
    w.findChild<QAction*>(action)->trigger();
    return sharecode::decode(QGuiApplication::clipboard()->text()).value_or(nlohmann::json());
}

nlohmann::json read(const QString& path) {
    QFile in(path);
    return in.open(QIODevice::ReadOnly) ? nlohmann::json::parse(in.readAll().toStdString(), nullptr, false) : nlohmann::json();
}

void edit(Run& run, const QString& text) {
    run.box->setPlainText(text);
    while (run.w.recalculationWaits()) QApplication::processEvents(QEventLoop::AllEvents, 20);
}

// One share code with two releases of a build played on.
void checkReleases(Run& run, VersionHistory*& history) {
    MainWindow& w = run.w;
    release(w, "Day 1", "<b>Starter</b> gear");
    edit(run, QString(windowcheck::kEdit) + "\n+50% additional damage");
    release(w, "Day 1", "");
    w.findChild<QAction*>("versionHistoryOpen")->trigger();
    QApplication::processEvents();
    history = w.findChild<VersionHistory*>();
    run.check(history && history->isVisible() && history->table()->rowCount() == 3 && history->table()->item(1, 0)->text() == "Day 1 (2)" &&
                  history->table()->item(2, 0)->text() == "Day 1" && history->table()->item(2, 3)->text().endsWith("T"),
              "two releases are in the Version history, newest first under the build, with their DPS and a name each");
    if (!history) return;
    const QString same = history->comparison();
    history->select(1);
    const QString grown = history->comparison();
    shot(*history, "history");
    run.check(same.contains("they are the same") && grown.contains("additional damage") && grown.contains("+50.00%"),
              "the history says what a version changed of the one before, and its DPS");
    if (!grown.contains("+50.00%")) run.lines << "     " + grown;
    history->select(0);
    auto* note = history->findChild<QLabel*>("versionNoteShown");
    run.check(note && note->text() == "<b>Starter</b> gear" && note->textFormat() == Qt::PlainText, "a version's notes show as typed, never as rich text");

    const nlohmann::json code = copied(w, "copyCode"), alone = copied(w, "copyCodeAlone");
    run.check(code.contains("versions") && tob::versionList(code["versions"]).size() == 2 && !alone.contains("versions") && !w.build().contains("versions"),
              "the share code carries both versions, the one without them the build alone, and the open build neither");
    const auto first = code.contains("versions") ? tob::versionBuild(code["versions"], 0) : std::nullopt;
    run.check(first && (*first)["extra_lines"] == nlohmann::json{windowcheck::kEdit}, "the first version in the code is the build as it was then");
}

// Every control, tile and board cell of every editing tab clicked, double-clicked, right-clicked and dragged from: nothing may
// change, and no window may open.
void checkReadOnly(Run& run) {
    MainWindow& w = run.w;
    const nlohmann::json before = w.build();
    auto* tabs = w.findChild<QTabWidget*>("editTabs");
    const int open = tabs->currentIndex();
    const auto windows = [] {
        int n = 0;
        for (const QWidget* top : QApplication::topLevelWidgets()) n += top->isVisible() && (top->windowType() == Qt::Dialog || top->windowType() == Qt::Popup);
        return n;
    };
    const int were = windows();
    int tried = 0, looks = 0;
    QStringList changed, clickable;
    for (int t = 0; t < tabs->count(); ++t) {
        if (tabs->tabText(t) == "Summary") continue;
        tabs->setCurrentIndex(t);
        QApplication::processEvents();
        QList<QPointer<QWidget>> all;
        for (QWidget* c : tabs->widget(t)->findChildren<QWidget*>()) all << c;
        for (const QPointer<QWidget>& c : all) {
            if (!c || !c->isVisible() || qobject_cast<QTabBar*>(c) || qobject_cast<QScrollBar*>(c)) continue;
            if (const auto* line = qobject_cast<QLineEdit*>(c); line && line->isClearButtonEnabled()) continue;   // a search box works, its menu too
            if (auto* b = qobject_cast<QPushButton*>(c); b && b->isEnabled() && !b->text().isEmpty() && !b->property("onlyLooks").toBool()) clickable << tabs->tabText(t) + ": " + b->text();
            const QPointF at(c->width() / 2.0, c->height() / 2.0), away = at + QPointF(40, 40);
            const auto mouse = [&](QEvent::Type type, const QPointF& p, Qt::MouseButton b, Qt::MouseButtons down) {
                if (!c) return;
                QMouseEvent e(type, p, c->mapToGlobal(p), b, down, Qt::NoModifier);
                QApplication::sendEvent(c, &e);
            };
            mouse(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
            mouse(QEvent::MouseMove, away, Qt::NoButton, Qt::LeftButton);
            mouse(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
            mouse(QEvent::MouseButtonDblClick, at, Qt::LeftButton, Qt::LeftButton);
            mouse(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
            mouse(QEvent::MouseButtonPress, at, Qt::RightButton, Qt::RightButton);
            if (c) {
                QContextMenuEvent menu(QContextMenuEvent::Mouse, at.toPoint(), c->mapToGlobal(at.toPoint()));
                QApplication::sendEvent(c, &menu);
            }
            if (c) {
                QKeyEvent key(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
                QApplication::sendEvent(c, &key);
            }
            ++tried;
            if (w.build() != before || windows() != were) {
                changed << tabs->tabText(t) + ": " + (c ? QString(c->metaObject()->className()) + " " + c->objectName() : QString("gone"));
                break;
            }
        }
        shot(w, qPrintable("readonly_" + tabs->tabText(t)));
    }
    run.check(tried > 300 && changed.isEmpty(), QString("read-only: %1 controls, tiles and cells clicked, dragged and right-clicked change nothing and open nothing %2").arg(tried).arg(changed.join(", ")));
    run.check(clickable.isEmpty(), "their buttons are greyed out " + clickable.join(", "));
    for (QPushButton* pick : tabs->findChildren<QPushButton*>(QRegularExpression("pickActive_[12]"))) {
        bool clicked = false;
        const auto link = QObject::connect(pick, &QPushButton::clicked, [&] { clicked = true; });
        pick->setChecked(false);
        for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            QMouseEvent e(type, QPointF(5, 5), pick->mapToGlobal(QPointF(5, 5)), Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(pick, &e);
        }
        QObject::disconnect(link);
        looks += clicked;
    }
    run.check(looks == 2 && w.build() == before, "a skill can still be picked to look at its supports");
    // So do the Talent Pages: each click shows another tree.
    QWidget* talents = nullptr;
    for (int t = 0; t < tabs->count(); ++t)
        if (tabs->tabText(t) == "Talents") talents = tabs->widget(t), tabs->setCurrentIndex(t);
    QApplication::processEvents();
    std::set<QString> shown;
    for (QPushButton* page : talents->findChildren<QPushButton*>())
        if (page->text().contains("Talent Page")) {
            for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                QMouseEvent e(type, QPointF(9, 9), page->mapToGlobal(QPointF(9, 9)), Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(page, &e);
            }
            QApplication::processEvents();
            for (const QWidget* box : talents->findChildren<QWidget*>(QRegularExpression("^reset[0-3]$")))
                if (box->isVisible()) {
                    shown.insert(box->objectName());
                    looks += !box->isEnabled();
                }
        }
    run.check(shown.size() == 4 && looks == 6 && w.build() == before, QString("every Talent Page can be looked at, its buttons greyed (%1, %2)").arg(shown.size()).arg(looks - 2));
    tabs->setCurrentIndex(open);
}

int greyedButtons(const MainWindow& w) {
    int n = 0;
    for (const QPushButton* b : w.findChild<QTabWidget*>("editTabs")->findChildren<QPushButton*>()) n += !b->isEnabled();
    return n;
}

// The loadout drop-down: the versions over the loadouts, each shown with one click, read-only; a loadout goes back.
void checkPicker(Run& run, const nlohmann::json& before) {
    MainWindow& w = run.w;
    auto* bar = w.findChild<LoadoutBar*>("loadoutBar");
    QComboBox* box = bar->picker();
    const auto rows = [&] {
        QStringList out;
        for (int i = 0; i < box->count(); ++i) out << box->itemText(i).section("  -  ", 0, 0);
        return out;
    };
    const auto pick = [&](const QString& name) {
        emit box->activated(static_cast<int>(rows().indexOf(name)));
        QApplication::processEvents();
    };
    const auto enabled = [&](const QString& name) { return bool(box->model()->flags(box->model()->index(static_cast<int>(rows().indexOf(name)), 0)) & Qt::ItemIsEnabled); };
    run.check(rows() == QStringList{"Snapshots (read-only)", "Day 1", "Day 1 (2)", "", "Build Loadouts", "Default", "", "Edit Loadouts..."} && !enabled("Snapshots (read-only)") &&
                  !enabled("Build Loadouts") && box->currentText().startsWith("Default") && box->itemText(1).endsWith("T"),
              "the drop-down lists the versions, then the loadouts, then Edit Loadouts...");
    if (!rows().contains("Day 1")) run.lines << "     " + rows().join(" | ");
    bar->waitForDps();
    const QString own = box->currentText();
    const int grey = greyedButtons(w);
    auto* copy = bar->findChild<QPushButton*>("versionCopy");
    const bool hidden = copy && !copy->isVisible();
    pick("Day 1");
    run.check(run.box->toPlainText() == windowcheck::kEdit && box->currentText().startsWith("Day 1  -") && rows().contains("Default") && !enabled("Edit Loadouts..."),
              "picking a version shows it, and the build's loadouts stay listed");
    pick("Day 1 (2)");
    const nlohmann::json second = w.build();
    run.check(run.box->toPlainText().contains("additional damage") && box->currentText().startsWith("Day 1 (2)"), "another version is one pick away");
    if (const QString dir = qEnvironmentVariable("TOB_VERSIONS_SHOT"); !dir.isEmpty()) {
        bar->waitForDps();
        box->showPopup();
        shot(*box->view()->window(), "picker_list");
        box->hidePopup();
        shot(w, "picker");
    }
    run.check(hidden && copy->isVisible(), "the buttons for a version are under the drop-down only while one is on screen");
    press(w, "versionCompare");
    auto* history = w.findChild<VersionHistory*>();
    run.check(history && history->isVisible() && history->selected() == 1 && history->comparison().contains("additional damage"), "Compare versions opens the history on what it changed");
    if (history) history->hide();
    QString file;
    answer<BuildBrowser>(w, [&file](BuildBrowser& b) {
        b.findChild<QPushButton*>("buildOk")->click();
        file = b.chosen();
    });
    press(w, "versionFile");
    run.check(read(file).value("extra_lines", nlohmann::json()) == second["extra_lines"] && !read(file).contains("versions") && w.build() == second,
              "a version is saved as a build file of its own, and stays on screen");
    QFile::remove(file);
    press(w, "versionCopy");
    run.check(tob::loadoutNames(w.build()) == std::vector<std::string>{"Default", "Day 1 (2)"} && run.box->toPlainText().contains("additional damage") &&
                  w.build()["inventory"].size() == before["inventory"].size() && !copy->isVisible(),
              "a version is copied to a new loadout of the build, which has its items already");
    run.undo->trigger();
    QApplication::processEvents();
    run.check(w.build() == before, "one Undo step");
    pick("Day 1 (2)");
    checkReadOnly(run);
    edit(run, "+1% damage");
    auto* said = w.findChild<QLabel*>("versionText");
    run.check(w.build() == second && !run.box->toPlainText().contains("+1% damage") && said && said->text().contains("This snapshot cannot be changed") &&
                  !w.windowTitle().contains('*'),
              "an edit to a version is taken back, and the bar over the tabs says why");
    pick("Default");
    run.check(w.build() == before && box->currentText() == own && run.undo->isEnabled(), "picking a loadout goes back to the build, its DPS and its Undo steps");
    run.check(greyedButtons(w) == grey, QString("and every button works again (%1 greyed, %2 before)").arg(greyedButtons(w)).arg(grey));
}

// A version is looked at in the window itself; the build comes back with its edits and Undo steps.
void checkView(Run& run, VersionHistory& history) {
    MainWindow& w = run.w;
    const nlohmann::json before = w.build();
    const QString title = w.windowTitle();
    auto* bar = w.findChild<QToolBar*>("versionBar");
    history.select(0);
    press(history, "versionView");
    run.check(!history.isVisible() && bar && bar->isVisible() && w.windowTitle().startsWith("Snapshot \"Day 1\"") && run.box->toPlainText() == windowcheck::kEdit &&
                  !w.findChild<QAction*>("releaseVersion")->isEnabled() && !run.undo->isEnabled(),
              "View shows the version in the whole window, under a bar that says so");
    auto* banner = w.findChild<QLabel*>("versionTitle");
    run.check(banner && banner->isVisible() && banner->text() == "Viewing build snapshot - Read Only", "a banner says it is a snapshot, read-only");
    shot(w, "viewing");
    // The autosave while it is on screen: the build that waits, with its versions.
    const QString autosave = QDir(prefs::dataFolder()).filePath("autosave.json");
    QFile::remove(autosave);
    for (int i = 0; i < 30 && !QFile::exists(autosave); ++i) windowcheck::wait(100);
    const nlohmann::json kept = read(autosave).value("build", nlohmann::json::object());
    run.check(kept.value("extra_lines", nlohmann::json()) == before["extra_lines"] && tob::versionList(kept.value("versions", nlohmann::json())).size() == 2,
              "meanwhile the autosave keeps the build that waits, not the version on screen");
    press(w, "versionBarBack");
    run.check(w.build() == before && w.windowTitle() == title && run.undo->isEnabled() && !bar->isVisible(), "Back brings the build, its name and its Undo steps back");

    checkPicker(run, before);

    w.findChild<QAction*>("versionHistoryOpen")->trigger();
    history.select(0);
    press(history, "versionRestore");
    const bool restored = run.box->toPlainText() == windowcheck::kEdit;
    run.undo->trigger();
    QApplication::processEvents();
    run.check(restored && w.build() == before, "Continue from it makes the version the build, one Undo step");
}

void checkDelete(Run& run, VersionHistory& history) {
    MainWindow& w = run.w;
    w.findChild<QAction*>("versionHistoryOpen")->trigger();
    for (const int left : {1, 0}) {
        history.select(0);
        answer<QMessageBox>(w, [](QMessageBox& box) { box.button(QMessageBox::Yes)->click(); });
        press(history, "versionDelete");
        if (left == 1) run.check(history.table()->rowCount() == 2 && history.table()->item(1, 0)->text() == "Day 1 (2)", "Delete takes one version out of the history");
    }
    history.hide();
    run.check(!copied(w, "copyCode").contains("versions"), "a build with no versions is shared as before");
}

} // namespace

// Saved and opened again with its versions, and a restart's hand-over; the version looked at is never written over the build.
void checkVersionFiles(MainWindow& w, const std::function<void(bool, const QString&)>& check) {
    const QString before = w.buildPath_, file = QDir(prefs::dataFolder()).filePath("versions.json");
    const nlohmann::json versions = w.versions_, build = w.build_;
    w.buildPath_ = file;
    check(w.saveBuild() && !w.dirty_ && read(file)["versions"] == versions, "Save writes the versions into the build's file");
    w.loadBuildPath(file);
    check(w.versions_ == versions && w.build_ == build && !w.dirty_, "opening it brings them back");
    w.setVersions(tob::removeVersion(versions, 0));
    check(w.dirty_, "a deleted version is an unsaved change");
    w.setVersions(versions);
    check(!w.dirty_, "and none once it is as saved");
    check(w.viewVersion(0) && w.buildPath_.isEmpty() && w.confirmDiscard() && w.buildPath_ == file, "opening another build leaves the version looked at first");
    check(w.writeResume() && w.resumeAfterUpdate() && w.versions_ == versions && !w.dirty_ && w.buildPath_ == file, "a restart keeps them");
    // Two builds with nothing in common: every part has its rows, by the names the game gives them.
    w.setVersions(tob::addVersion(tob::addVersion(nlohmann::json::array(), read(QDir(w.dataDir_).filePath("builds/youga_ultimate_one.json")), {.name = "Other"}), build, {.name = "Mine"}));
    w.openVersionHistory();
    w.versionHistory_->select(1);
    const QString all = w.versionHistory_->comparison();
    QStringList left;
    for (const char* part : {"Hero", "Memory of Origin", "Talents", "Slates", "Pactspirits", "Follower", "Skills", "Gear", "Config", "Immolating World", "Goddess_of_Knowledge", "Main skill"})
        if (!all.contains(part)) left << part;
    check(left.isEmpty(), "two different builds compared: every part is listed " + left.join(", "));
    w.versionHistory_->resize(1320, 4100);   // all of it
    shot(*w.versionHistory_, "compared");
    // The pointer on a belt's pair: both cards, before's on the left, neither over the other.
    VersionChanges* changes = w.versionHistory_->changes();
    for (QWidget* pair : changes->findChildren<QWidget*>("versionPair")) {
        if (pair->findChildren<ItemTile*>().size() != 2 || !pair->findChildren<QGraphicsEffect*>().isEmpty()) continue;
        QEnterEvent enter(QPointF(5, 5), QPointF(5, 5), QPointF(pair->mapToGlobal(QPoint(5, 5))));
        QApplication::sendEvent(pair, &enter);
        const auto& cards = changes->cards();
        if (!cards[0]->isVisible() || !cards[1]->isVisible()) continue;
        check(cards[0]->geometry().right() < cards[1]->geometry().left(), "pointing at a changed item shows both cards side by side");
        shot(*cards[0], "card_before");
        shot(*cards[1], "card_after");
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(pair, &leave);
        check(!cards[0]->isVisible() && !cards[1]->isVisible(), "and leaving it hides them");
        break;
    }
    for (QWidget* pair : changes->findChildren<QWidget*>("versionPair")) {   // the helmet that is gone
        if (pair->findChildren<ItemTile*>().size() != 2 || pair->findChildren<QGraphicsEffect*>().isEmpty()) continue;
        QEnterEvent enter(QPointF(5, 5), QPointF(5, 5), QPointF(pair->mapToGlobal(QPoint(5, 5))));
        QApplication::sendEvent(pair, &enter);
        const auto said = [&](int k) {
            QStringList words;
            for (const QLabel* l : changes->cards()[k]->findChildren<QLabel*>()) words << l->text();
            return words;
        };
        check(changes->cards()[1]->isVisible() && said(0).contains("Removed") && said(1).contains("After") && said(1).contains("Empty"),
              "a removed item's card says Removed, beside an empty one");
        shot(*changes->cards()[0], "card_removed");
        shot(*changes->cards()[1], "card_empty");
        changes->hideCards();
        break;
    }
    bool named = false;   // a memory's card says which affixes are fixed and which random
    for (QWidget* pair : changes->findChildren<QWidget*>("versionPair")) {
        QEnterEvent enter(QPointF(5, 5), QPointF(5, 5), QPointF(pair->mapToGlobal(QPoint(5, 5))));
        QApplication::sendEvent(pair, &enter);
        QStringList words;
        for (const QLabel* l : changes->cards()[0]->findChildren<QLabel*>()) words << l->text();
        named = changes->cards()[0]->isVisible() && words.filter("Fixed affixes").size() && words.filter("Random affixes").size();
        if (named) shot(*changes->cards()[0], "card_memory");
        changes->hideCards();
        if (named) break;
    }
    check(named, "a memory's card says which affixes are fixed and which are random");
    int outlined = 0;   // each board's first slate that is not on the other one as it is
    for (QWidget* board : changes->findChildren<QWidget*>("versionSlates")) {
        const QPointF at = board->property("hoverPoint").toPoint();
        QMouseEvent move(QEvent::MouseMove, at, board->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(board, &move);
        outlined += changes->cards()[0]->isVisible() && changes->cards()[1]->isVisible();
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(board, &leave);
    }
    check(outlined == 2, QString("both slate boards are shown, and an outlined slate shows both cards (%1)").arg(outlined));
    check(!changes->findChildren<QWidget*>("versionSetups").isEmpty(), "another skill or Pactspirit stands whole beside the one before");
    // Every other picture too: its card, or at least no crash on a build's odd entry; and each talent of a tree.
    int shown = 0, silent = 0;
    const auto point = [&](QWidget* at) {
        QEnterEvent enter(QPointF(5, 5), QPointF(5, 5), QPointF(at->mapToGlobal(QPoint(5, 5))));
        QApplication::sendEvent(at, &enter);
        const bool any = changes->cards()[0]->isVisible() || changes->cards()[1]->isVisible() || SkillCard::instance()->isVisible();
        ++(any ? shown : silent);
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(at, &leave);
        SkillCard::hideNow();
    };
    for (QWidget* pair : changes->findChildren<QWidget*>("versionPair"))
        if (pair->findChildren<QWidget*>("summaryHover").isEmpty()) point(pair);
    for (QWidget* chip : changes->findChildren<QWidget*>("summaryHover")) point(chip);
    check(shown > 60 && silent <= 1, QString("%1 of the changes show their card, %2 do not (the hero's own)").arg(shown).arg(silent));
    int talents = 0;
    for (QWidget* tree : changes->findChildren<QWidget*>("versionTree"))
        for (int x = 5; x < tree->width(); x += 20)
            for (int y = 5; y < tree->height(); y += 20) {
                QMouseEvent move(QEvent::MouseMove, QPointF(x, y), tree->mapToGlobal(QPointF(x, y)), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(tree, &move);
                talents += changes->cards()[0]->isVisible();
            }
    changes->hideCards();
    check(talents > 100, "the talents of the changed pages show theirs");
    w.versionHistory_->hide();
    w.loadBuildPath(before);
    QFile::remove(file);
}

void windowcheck::versions(Run& run) {
    VersionHistory* history = nullptr;
    checkReleases(run, history);
    if (!history) return;
    checkView(run, *history);
    checkVersionFiles(run.w, run.check);   // ends on the build as it was opened, without versions
    release(run.w, "Day 1", {});
    release(run.w, "Day 1", {});
    checkDelete(run, *history);
    edit(run, kEdit);
}
