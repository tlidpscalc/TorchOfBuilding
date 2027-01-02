#pragma once

#include <QColor>
#include <QPixmap>
#include <QString>
#include <QWidget>

#include <vector>

#include "Keywords.h"
#include "ModDps.h"

class QHBoxLayout;
class QLineEdit;
class QListWidget;

// The Crafter's game-style pieces (owner's screenshots, 2026-10-31).

// One affix slot of the item, as the game's crafting screen draws it: a strip of the tier's colour on the left with
// the tier box (or a blend's pot, a Sequence's ring) inside it, the line in large wrapped text, and a ring on the
// right that shows a check when the slot is selected. An empty slot reads "Empty affix".
class BoardSlot : public QWidget {
    Q_OBJECT

public:
    explicit BoardSlot(QWidget* parent = nullptr);
    // tier: "T1", "T0+"...; empty with no icon for a plain line. icon: drawn in the strip instead of a tier box.
    void setContent(const QString& text, const QString& tier, const QColor& colour, const QPixmap& icon = {},
                    bool empty = false, const QColor& textColour = {});
    void setShown(const QString& text);   // painted in place of text(): the same in the app's language (Lang.h)
    const QString& shownText() const { return shown_; }
    void setSelected(bool selected);
    void setDps(const ModDpsValue& value);   // what its mod adds, left of the ring
    void clearDps();
    const ModDpsValue& dps() const { return dps_; }
    bool showsDps() const { return hasDps_; }
    QString text() const { return text_; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    QSize sizeHint() const override { return {380, heightForWidth(380)}; }

signals:
    void clicked();

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;   // Space and Enter, where it takes the focus
    void enterEvent(QEnterEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    QFont textFont() const;
    keywords::Text words_;   // the text as painted, with its keywords
    QString text_, shown_, tier_;
    QColor colour_, textColour_;
    QPixmap icon_;
    ModDpsValue dps_;
    bool hasDps_ = false;
    bool empty_ = false, selected_ = false, hover_ = false;
};

// One possible affix in the picker: white wrapped text on a grey box, the tier box on the right; dimmed with the
// game's reason in brackets when it cannot be added.
class PickRow : public QWidget {
    Q_OBJECT

public:
    explicit PickRow(QWidget* parent = nullptr);
    void setContent(const QString& text, const QString& tier, const QColor& colour, bool enabled, const QString& why = {});
    void setIcon(const QPixmap& icon);   // on the left
    void setShown(const QString& text, const QString& why);   // painted in place of them: the same in the app's language
    QString shown() const;   // as painted: the line and the reason under it
    void setSelected(bool selected);
    void setDps(const ModDpsValue& value);   // the change from picking it, left of the tier box
    const ModDpsValue& dps() const { return dps_; }
    bool showsDps() const { return hasDps_; }
    QString text() const { return text_; }
    bool available() const { return enabled_; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    QSize sizeHint() const override { return {420, heightForWidth(420)}; }

signals:
    void clicked();

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void enterEvent(QEnterEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    QFont textFont() const;
    int textLeft() const { return icon_.isNull() ? 12 : 54; }
    int tierWidth() const { return tier_.isEmpty() && !icon_.isNull() ? 12 : 56; }   // a row with a picture and no tier has no box for one
    QPixmap icon_;
    keywords::Text words_;   // the text as painted, with its keywords
    QString text_, shown_, tier_, why_;
    QColor colour_;
    ModDpsValue dps_;
    bool hasDps_ = false;
    bool enabled_ = true, selected_ = false, hover_ = false;
};

// What a legendary's random line can roll, as the picker's rows (owner, 2027-01-02: it was a plain list), with a search when
// there are many. `options` holds them, out of sight: its current row is the chosen one, its disabled rows cannot be picked.
class PickList : public QWidget {
    Q_OBJECT

public:
    explicit PickList(QListWidget* options, QWidget* parent = nullptr);   // takes ownership
    void refresh();   // after a change of the options' flags
    PickRow* row(int index) const { return rows_[static_cast<std::size_t>(index)]; }
    void search(const QString& text);

private:
    QListWidget* options_;
    QLineEdit* search_;
    std::vector<PickRow*> rows_;
};

// "Tier:" and a row of tier boxes to pick from; the chosen one is lit.
class TierBar : public QWidget {
    Q_OBJECT

public:
    explicit TierBar(QWidget* parent = nullptr);
    void setTiers(const std::vector<std::string>& tiers, const std::string& chosen);   // "7" ... "1", "0"
    std::string chosen() const { return chosen_; }

signals:
    void tierChosen(const std::string& tier);

private:
    QHBoxLayout* boxes_;
    std::string chosen_;
};
