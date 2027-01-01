// The window check's undo area: Undo and Redo (by menu and keys, no window popping up, the selection kept), the autosave,
// and when an edit is recalculated.
#include "window_check.h"

#include "ConfigPage.h"
#include "Editors.h"
#include "MainWindow.h"
#include "TalentEditor.h"

#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QToolButton>

#include <algorithm>

// Qt's own entry for a key press's shortcut handling (QtGui exports it for QTest); the window test sends Ctrl+Z with it.
Q_GUI_EXPORT bool qt_sendShortcutOverrideEvent(QObject* o, ulong timestamp, int k, Qt::KeyboardModifiers mods,
                                               const QString& text = QString(), bool autorep = false, ushort count = 1);

// UI test (owner, 2026-12-22): a click recalculates at once, one Undo step a click; typing waits for its pause, and an edit
// made while a button is down waits until the button is up.
static void checkClickRecalculates(QWidget& w, QAction* undo, const std::function<void(bool, const QString&)>& check) {
    auto* window = qobject_cast<MainWindow*>(&w);
    auto* talents = w.findChild<TalentEditor*>();
    QToolButton* node = nullptr;   // a talent's cell
    if (talents)
        for (QToolButton* b : talents->findChildren<QToolButton*>())
            if (!node && b->property("page").isValid() && b->isEnabled() && !b->text().isEmpty()) node = b;
    QPlainTextEdit* text = nullptr;
    if (auto* config = w.findChild<ConfigPage*>()) text = config->findChild<QPlainTextEdit*>();
    if (!window || !node || !text) return check(false, "a click recalculates at once (no talent or Custom modifiers box found)");
    auto mouse = [node](QEvent::Type type) {
        const QPointF at = node->rect().center();
        QMouseEvent e(type, at, node->mapToGlobal(at), Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                      Qt::NoModifier);
        QApplication::sendEvent(node, &e);
    };
    QElapsedTimer clock;
    // The time has the recalculation itself in it, which a busy PC (GitHub's) can hold up: the best of up to three tries counts.
    constexpr int kTries = 3;
    bool asked = true, step = true;
    qint64 took = 5000;
    for (int i = 0; i < kTries && took >= 300; ++i) {
        clock.start();
        mouse(QEvent::MouseButtonPress);
        mouse(QEvent::MouseButtonRelease);
        asked = asked && window->recalculationWaits();
        while (window->recalculationWaits() && clock.elapsed() < 5000) QApplication::processEvents();
        took = std::min(took, clock.elapsed());
        step = step && undo->isEnabled();
        undo->trigger();
        QApplication::processEvents();
    }
    check(asked && step && took < 300, QString("a click on a talent recalculates at once (%1 ms)").arg(took));
    // Typing: the key press comes first, as the keyboard's does.
    const QString was = text->toPlainText();
    QKeyEvent key(QEvent::KeyPress, Qt::Key_X, Qt::NoModifier, "x");
    clock.restart();
    QApplication::sendEvent(text, &key);
    const bool waits = text->toPlainText() != was && window->recalculationWaits();
    while (window->recalculationWaits() && clock.elapsed() < 5000) QApplication::processEvents();
    check(waits && clock.elapsed() >= 280, "typing recalculates once it pauses");
    undo->trigger();
    QApplication::processEvents();
    // An edit made with the button down (a slider's drag): worked out as the button goes up.
    bool held = true;
    took = 5000;
    for (int i = 0; i < kTries && took >= 180; ++i) {
        mouse(QEvent::MouseButtonPress);
        text->setPlainText(was + "+1% damage");
        held = held && window->recalculationWaits();
        clock.restart();
        QMouseEvent up(QEvent::MouseButtonRelease, QPointF(-50, -50), node->mapToGlobal(QPointF(-50, -50)), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(node, &up);   // off the talent: only the edit above counts
        while (window->recalculationWaits() && clock.elapsed() < 5000) QApplication::processEvents();
        took = std::min(took, clock.elapsed());
        undo->trigger();
        QApplication::processEvents();
    }
    check(held && took < 180, QString("letting go of the button ends the wait (%1 ms)").arg(took));
    check(text->toPlainText() == was, "the edits undone, the text is as it was");
}

// UI test: Undo and Redo keep each tab's selection (alpha feedback, 2026-11-01: the Skills tab went back to the first
// skill).
static void checkSelectionKept(QWidget& w, QAction* undo, QAction* redo, const std::function<void(bool, const QString&)>& check) {
    if (auto* skills = w.findChild<SkillsEditor*>()) {
        skills->selectSkillForTest("active", 2);
        undo->trigger();
        QApplication::processEvents();
        const auto afterUndo = skills->selectedSkillForTest();
        redo->trigger();
        QApplication::processEvents();
        const auto afterRedo = skills->selectedSkillForTest();
        check(afterUndo == std::pair<std::string, int>{"active", 2} && afterRedo == afterUndo,
              "Undo and Redo keep the Skills tab's selected skill");
    } else {
        check(false, "Undo and Redo keep the Skills tab's selected skill (no Skills tab found)");
    }
}

// Another skill picked for a slot: its supports stay, those it cannot take greyed out after the recalculation, and one Undo
// brings the old skill back with all of them working.
static void checkSkillSwapUndo(QWidget& w, QAction* undo, const std::function<void(bool, const QString&)>& check) {
    auto* skills = w.findChild<SkillsEditor*>();
    if (!skills) return check(false, "a skill swap is one Undo step (no Skills tab found)");
    const auto cards = [&](int slot) {
        QStringList out = {skills->cardForTest(QString("active:%1").arg(slot)).first};
        skills->selectSkillForTest("active", slot);
        for (int k = 0; k < 5; ++k) out << skills->cardForTest(QString("support:%1").arg(k)).first;
        return out;
    };
    const auto greyed = [&] {
        int n = 0;
        for (int k = 0; k < 5; ++k) n += skills->supportGreyForTest(k);
        return n;
    };
    // Slot 1's skill comes from an item here (Immolating World), so the first slot that can be changed.
    int slot = -1;
    for (int i = 4; i >= 0; --i)
        if (!skills->skillLocked("active", i) && cards(i).filter(QRegularExpression(".")).size() > 1) slot = i;
    if (slot < 0) return check(false, "a skill swap is one Undo step (no skill with supports that can be changed)");
    const QStringList before = cards(slot);
    const int greyBefore = greyed();
    skills->setSkillAt("active", slot, "Thunder Spike", 20);
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 700) QApplication::processEvents(QEventLoop::AllEvents, 20);
    const QStringList after = cards(slot);
    const int greyAfter = greyed();
    const bool weapon = skills->skillGreyForTest("active", slot);   // this build holds wands
    undo->trigger();
    QApplication::processEvents();
    const QStringList back = cards(slot);
    check(after[0] == "Thunder Spike" && after.mid(1) == before.mid(1) && greyAfter > 0 && greyBefore == 0 && weapon && back == before && greyed() == 0,
          QString("a skill swap keeps the supports and is one Undo step: %1 -> %2 (%3 grey) -> %4").arg(before.join(", "), after.join(", ")).arg(greyAfter).arg(back.join(", ")));
}

// An edit is one Undo step, marks the build unsaved and is autosaved; Undo and Redo take it back and bring it again.
static void checkUndoRedo(MainWindow& w, QAction* undo, QAction* redo, QPlainTextEdit* box,
                          const std::function<void(bool, const QString&)>& check, QStringList& lines) {
    using windowcheck::wait;
    const QString autosave = QDir(qEnvironmentVariable("TOB_SETTINGS_DIR")).filePath("autosave.json");
    box->setPlainText("+10% Spell Damage");
    wait(700);   // past the recalculation pause: one undo step
    check(undo->isEnabled() && w.windowTitle().contains('*'), "an edit can be undone and marks the build unsaved");
    wait(700);
    check(QFile::exists(autosave), "unsaved changes are autosaved");
    // No window opens while Undo and Redo reload the tabs (alpha feedback, 2026-11-01: "a random pop up every
    // step"): every window shown during them is noted.
    struct ShownWindows : QObject {
        QWidget* main = nullptr;
        QStringList seen;
        bool eventFilter(QObject* o, QEvent* e) override {
            if (e->type() == QEvent::Show)
                if (auto* widget = qobject_cast<QWidget*>(o); widget && widget->isWindow() && widget != main)
                {
                    QString what = QString(widget->metaObject()->className()) + " '" + widget->objectName() + "' " +
                                   QString("%1x%2").arg(widget->width()).arg(widget->height());
                    if (auto* label = qobject_cast<QLabel*>(widget))
                        what += " text '" + label->text().left(60) + "'" +
                                (label->pixmap().isNull() ? QString() : QString(" with a picture"));
                    if (!widget->toolTip().isEmpty()) what += " tooltip '" + widget->toolTip().left(60) + "'";
                    seen << what;
                }
            return false;
        }
    };
    auto* opened = new ShownWindows;
    opened->main = &w;
    qApp->installEventFilter(opened);
    undo->trigger();
    QApplication::processEvents();
    check(box->toPlainText().isEmpty() && !w.windowTitle().contains('*') && redo->isEnabled(),
          "Undo restores the build as opened (clean again), and Redo is offered");
    check(!QFile::exists(autosave), "the autosave goes once the build is back to its saved state");
    redo->trigger();
    QApplication::processEvents();
    check(box->toPlainText() == "+10% Spell Damage" && w.windowTitle().contains('*') && !redo->isEnabled(),
          "Redo brings the edit back");
    qApp->removeEventFilter(opened);
    for (const QString& s : opened->seen) lines << "     shown during Undo/Redo: " + s;
    check(opened->seen.isEmpty(), "no window pops up during Undo and Redo");
    delete opened;
    // Ctrl+Z and Ctrl+Y reach Undo and Redo unless the box with the focus has typing of its own to undo (alpha
    // feedback, 2026-11-01: the keys did nothing). A box takes a key when it accepts its ShortcutOverride.
    {
        auto takes = [](QWidget* target, QKeySequence::StandardKey key) {
            const QKeySequence seq(key);
            QKeyEvent e(QEvent::ShortcutOverride, seq[0].key(), seq[0].keyboardModifiers());
            QApplication::sendEvent(target, &e);
            return e.isAccepted();
        };
        QWidget* focus = QApplication::focusWidget();
        lines << "     focus at start: " + QString(focus ? focus->metaObject()->className() : "none");
        QAbstractSpinBox* spin = nullptr;
        for (QAbstractSpinBox* s : w.findChildren<QAbstractSpinBox*>())
            if (!s->isReadOnly()) spin = s;
        QLineEdit* search = windowcheck::searchBox(w, "Search");
        bool ok = spin && search;
        if (spin) {
            spin->setFocus();
            ok = ok && !takes(spin, QKeySequence::Undo) && !takes(spin, QKeySequence::Redo);
        }
        if (search) {
            search->setFocus();
            ok = ok && !takes(search, QKeySequence::Undo);
            search->insert("abc");   // typed: Ctrl+Z is the box's own until its typing is undone
            ok = ok && takes(search, QKeySequence::Undo);
            search->undo();
            ok = ok && !takes(search, QKeySequence::Undo) && takes(search, QKeySequence::Redo);
            search->clear();
        }
        check(ok, "Ctrl+Z and Ctrl+Y reach Undo and Redo from a box with nothing of its own to undo");
        // And end to end, through Qt's shortcut handling as a key press goes: Ctrl+Z with the focus in a number
        // box undoes the last build edit, Ctrl+Y brings it back.
        if (spin) {
            w.activateWindow();
            spin->setFocus();
            QApplication::processEvents();
            const QString before = box->toPlainText();
            qt_sendShortcutOverrideEvent(spin, 0, Qt::Key_Z, Qt::ControlModifier);
            QApplication::processEvents();
            const QString undone = box->toPlainText();
            qt_sendShortcutOverrideEvent(spin, 0, Qt::Key_Y, Qt::ControlModifier);
            QApplication::processEvents();
            check(before == "+10% Spell Damage" && undone.isEmpty() && box->toPlainText() == before,
                  "Ctrl+Z and Ctrl+Y undo and redo the build with the focus in a number box");
        }
    }
}

void windowcheck::undo(Run& run) {
    // This area makes the edit the others start with, so the build is first taken back to how it was opened.
    while (run.undo->isEnabled()) run.undo->trigger();
    checkUndoRedo(run.w, run.undo, run.redo, run.box, run.check, run.lines);
    checkSelectionKept(run.w, run.undo, run.redo, run.check);
    checkClickRecalculates(run.w, run.undo, run.check);
    run.box->setPlainText("+10% Spell Damage\n+5% Cast Speed");
    wait(700);
    run.box->setPlainText("+10% Spell Damage\n+5% Cast Speed\n+3% Attack Speed");
    wait(700);
    run.undo->trigger();
    run.undo->trigger();
    QApplication::processEvents();
    run.check(run.box->toPlainText() == "+10% Spell Damage", "two separate edits are two undo steps");
    checkSkillSwapUndo(run.w, run.undo, run.check);
}
