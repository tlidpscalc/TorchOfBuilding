#pragma once

#include <QColor>
#include <QPixmap>
#include <QString>
#include <QWidget>

#include <functional>

// The round pictures with hover cards the Summary tab and the version history are made of.

// A picture (a box with the caption's initials when there is none), its caption beside it, and a small badge on its
// corner (a talent's points). Hovering it shows its source tab's card; a click does nothing.
class HoverChip : public QWidget {
public:
    HoverChip(const QPixmap& picture, int size, const QString& text, const QString& badge = {});
    std::function<void(QWidget*)> show;
    std::function<void()> hide;

protected:
    void enterEvent(QEnterEvent*) override;
    void leaveEvent(QEvent*) override;
    void hideEvent(QHideEvent*) override;
};

// Pictures in a row with a line from each to the next (a Pactspirit's chain).
class LinkedRow : public QWidget {
public:
    LinkedRow();
    void add(QWidget* w);
    void finish();   // the rest of the row stays empty

protected:
    void paintEvent(QPaintEvent*) override;
};

// A picture in a circle of `fill`, ringed in `ring` (skills, supports, memories, a Pactspirit's chain).
QPixmap roundIcon(const QPixmap& picture, int size, const QColor& fill, const QColor& ring, qreal dpr, double inset = 0.1);
// An empty slot: a dark circle with a +, or a dashed one without (nothing is there, and nothing to add).
QPixmap emptySlot(int size, qreal dpr, bool plus = true);
