#pragma once

#include <QObject>
#include <QPointer>

#include <functional>
#include <vector>

class QPushButton;
class QWidget;

// Keeps the editing tabs from changing anything while a build snapshot is looked at (owner, 2027-01-01: taking an edit back
// afterwards was not enough, items and slates could still be picked up). Clicks, drags, drops, typing, the wheel over a value
// and right-clicks on a guarded page go nowhere, and its buttons and boxes are greyed out; hover cards, scrolling, tabs,
// search boxes and what is marked kOnlyLooks (a control that only chooses what is shown) work as ever.
class ReadOnlyGuard : public QObject {
public:
    static constexpr const char* kOnlyLooks = "onlyLooks";

    // `refused`: an edit was tried.
    ReadOnlyGuard(QObject* parent, std::function<void()> refused);
    void guard(QWidget* page) { pages_.push_back(page); }
    // Once more after the pages were filled: they may have enabled a control again.
    void setActive(bool on);

protected:
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    enum class Access { Free, Click, None };   // not on a guarded page, or looking only; a plain click; nothing
    Access accessOf(const QWidget* w) const;
    bool onPage(const QWidget* w) const;

    std::function<void()> refused_;
    std::vector<QPointer<QWidget>> pages_;
    std::vector<QPointer<QWidget>> greyed_;
    bool active_ = false;
};
