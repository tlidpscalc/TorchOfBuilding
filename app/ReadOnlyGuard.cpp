#include "ReadOnlyGuard.h"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSlider>
#include <QTabBar>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>

namespace {

bool searchBox(const QWidget* w) {   // the app's search boxes are the ones with a clear button
    const auto* line = qobject_cast<const QLineEdit*>(w);
    return line && line->isClearButtonEnabled() && !qobject_cast<const QComboBox*>(w->parentWidget()) && !qobject_cast<const QAbstractSpinBox*>(w->parentWidget());
}

bool holdsValue(const QWidget* w) {   // turned by the wheel and by the page keys
    for (; w && !w->isWindow(); w = w->parentWidget())
        if (qobject_cast<const QAbstractSpinBox*>(w) || qobject_cast<const QComboBox*>(w) || qobject_cast<const QSlider*>(w)) return true;
    return false;
}

const QWidget* textBox(const QWidget* w) {   // the box or its viewport
    for (const QWidget* at : {w, static_cast<const QWidget*>(w->parentWidget())})
        if (qobject_cast<const QPlainTextEdit*>(at) || qobject_cast<const QTextEdit*>(at)) return at;
    return nullptr;
}

bool looksOnly(const QKeyEvent& key, const QWidget* w) {
    if (key.matches(QKeySequence::Copy) || key.matches(QKeySequence::SelectAll)) return true;
    switch (key.key()) {
    case Qt::Key_Control:
    case Qt::Key_Shift:
    case Qt::Key_Alt:
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
    case Qt::Key_Escape: return true;
    case Qt::Key_Up:
    case Qt::Key_Down:
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_PageUp:
    case Qt::Key_PageDown:
    case Qt::Key_Home:
    case Qt::Key_End: return !holdsValue(w);
    default: return false;
    }
}

} // namespace

ReadOnlyGuard::ReadOnlyGuard(QObject* parent, std::function<void()> refused) : QObject(parent), refused_(std::move(refused)) {}

bool ReadOnlyGuard::onPage(const QWidget* w) const {   // also in a window a page opened
    for (; w; w = w->parentWidget())
        for (const auto& page : pages_)
            if (page == w) return true;
    return false;
}

ReadOnlyGuard::Access ReadOnlyGuard::accessOf(const QWidget* w) const {
    if (!onPage(w)) return Access::Free;
    for (const QWidget* at = w; at; at = at->parentWidget()) {
        if (qobject_cast<const QScrollBar*>(at) || qobject_cast<const QTabBar*>(at) || searchBox(at)) return Access::Free;
        if (at->property(kOnlyLooks).toBool()) return Access::Click;
    }
    return Access::None;
}

void ReadOnlyGuard::setActive(bool on) {
    if (on && !active_) qApp->installEventFilter(this);
    if (!on && active_) qApp->removeEventFilter(this);
    active_ = on;
    if (!on) {
        for (const auto& w : greyed_)
            if (w) w->setEnabled(true);
        greyed_.clear();
        return;
    }
    // An editing window left open (crafting, enhancing) has nothing to do here.
    for (QWidget* top : QApplication::topLevelWidgets())
        if (top->isVisible() && top->windowType() == Qt::Dialog && onPage(top)) top->close();
    for (const auto& page : pages_)
        if (page)
            for (QWidget* w : page->findChildren<QWidget*>()) {
                const bool control = qobject_cast<QPushButton*>(w) || qobject_cast<QToolButton*>(w) || qobject_cast<QCheckBox*>(w) || qobject_cast<QComboBox*>(w) || qobject_cast<QAbstractSpinBox*>(w) ||
                                     qobject_cast<QSlider*>(w) || (qobject_cast<QLineEdit*>(w) && !holdsValue(w));
                // A picture button (a board's cell, a talent) keeps its look: it is there to be pointed at.
                const auto* picture = qobject_cast<QAbstractButton*>(w);
                if (!control || !w->isEnabled() || accessOf(w) != Access::None || (picture && picture->text().isEmpty())) continue;
                w->setEnabled(false);
                greyed_.emplace_back(w);
            }
}

bool ReadOnlyGuard::eventFilter(QObject* object, QEvent* event) {
    const QEvent::Type type = event->type();
    switch (type) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseMove:
    case QEvent::ContextMenu:
    case QEvent::Wheel:
    case QEvent::KeyPress:
    case QEvent::InputMethod:
    case QEvent::DragEnter:
    case QEvent::DragMove:
    case QEvent::Drop: break;
    default: return false;
    }
    if (!object->isWidgetType()) return false;
    const auto* w = static_cast<QWidget*>(object);
    const Access access = accessOf(w);
    if (access == Access::Free) return false;
    switch (type) {
    case QEvent::MouseMove:   // with a button down it would pick something up; else it only hovers
        return static_cast<QMouseEvent*>(event)->buttons() != Qt::NoButton && !textBox(w);
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease: {
        const bool left = static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton;
        if (left && access == Access::Click && type == QEvent::MouseButtonRelease)   // what is shown next has its controls set anew
            QTimer::singleShot(0, this, [this] { if (active_) setActive(true); });
        if (left && (access == Access::Click || textBox(w))) return false;   // text may be selected and copied
        break;
    }
    case QEvent::MouseButtonDblClick:
        if (textBox(w)) return false;
        break;
    case QEvent::Wheel:
        if (!holdsValue(w)) return false;
        event->ignore();   // the page under it scrolls
        return true;
    case QEvent::KeyPress:
        if (looksOnly(*static_cast<QKeyEvent*>(event), w)) return false;
        break;
    case QEvent::DragEnter:
    case QEvent::DragMove:
    case QEvent::Drop: event->ignore(); return true;
    default: break;
    }
    event->accept();
    if (type == QEvent::MouseButtonPress || type == QEvent::KeyPress) refused_();
    return true;
}
