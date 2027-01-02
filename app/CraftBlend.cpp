// A legendary belt's Blending Ritual (owner, 2027-01-02: its drop-down was poor beside the rest): a slot over the legendary's
// lines, as on a crafted belt, which opens the same picker (tabs, search, each ritual with its DPS). The picker is one widget,
// on the board of the item's kind.
#include "CraftDialog.h"

#include "CraftBoard.h"
#include "GameImages.h"
#include "GearView.h"

#include <QBoxLayout>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>

#include <algorithm>

#include <nlohmann/json.hpp>

// The slot and its heading, above the legendary's own lines.
void CraftDialog::addLegendaryBlend(QVBoxLayout* column) {
    legendaryBlendHead_ = new QLabel;
    QFont f = legendaryBlendHead_->font();
    f.setPointSizeF(f.pointSizeF() * 1.1);
    legendaryBlendHead_->setFont(f);
    legendaryBlend_ = new BoardSlot;
    column->addWidget(legendaryBlendHead_);
    column->addWidget(legendaryBlend_);
    connect(legendaryBlend_, &BoardSlot::clicked, this, [this] { selectSlot(7); });
}

// Over the rituals, whatever tab each is on.
QLineEdit* CraftDialog::makeBlendSearch() {
    blendSearch_ = new QLineEdit;
    blendSearch_->setPlaceholderText(tr("Search Blending Rituals"));
    blendSearch_->setClearButtonEnabled(true);
    blendSearch_->hide();
    connect(blendSearch_, &QLineEdit::textChanged, this, [this] { refreshBoard(); });
    return blendSearch_;
}

void CraftDialog::searchBlends(const QString& text) { blendSearch_->setText(text); }

// The picker goes to the board of the item's kind.
void CraftDialog::placePicker() {
    QHBoxLayout* board = kind_->currentIndex() == 2 ? legendaryBoard_ : affixBoard_;
    if (board->indexOf(pickBox_) < 0) board->addWidget(pickBox_, 1);
}

// What a Blending slot shows, on either board: the ritual with its pot; medium and core talents in T1's colour, an aromatic one
// in T0's (owner, 2026-10-31).
void CraftDialog::showBlend(BoardSlot* tile, QLabel* head) {
    const bool has = !blendingRoll_->text().isEmpty(), ultimate = has && isUltimateRitual(slotText(7).toStdString());
    tile->setContent(slotText(7), {}, tierColor(ultimate ? 0 : 1), has ? blendingPot(ultimate, 22) : QPixmap(), !has);
    tile->setShown(slotShown(7));
    head->setText(tr("Blending Affix (%1/1)").arg(has ? 1 : 0));
}

// A ritual's picture in the list: its core talent's, else the pot, as small as on the slot (owner, 2027-01-02).
QPixmap CraftDialog::blendPicture(const QString& ritual) {
    const bool named = ritual.startsWith('[');
    const std::string name = named ? ritual.mid(1, ritual.indexOf(']') - 1).toStdString() : std::string();
    if (named)
        if (const QPixmap talent = coreTalentImage({}, name); !talent.isNull()) return talent;
    QPixmap picture(108, 108);   // a row's picture is 36 wide: three times that, for scaled screens
    picture.fill(Qt::transparent);
    QPainter p(&picture);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawPixmap(QRect(24, 24, 60, 60), blendingPot(named && isUltimateRitual(name), 60));
    return picture;
}

// A Sequence's ring, as on the item's card: in T1's colour, an Advanced one in T0's. One size on the slot and in the list (owner,
// 2027-01-02).
QPixmap CraftDialog::sequenceRing(bool advanced, int across) {
    QPixmap picture(across * 3, across * 3);
    picture.fill(Qt::transparent);
    QPainter p(&picture);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(tierColor(advanced ? 0 : 1), 6));
    p.drawEllipse(QRectF(picture.rect()).center(), 21.0, 21.0);
    return picture;
}

// A legendary's side of refreshBoard: its Blending slot (belts), and the picker in place of the line's editor while that is open.
void CraftDialog::refreshLegendaryBlend() {
    const bool belt = blending_->count() > 1;
    blendOpen_ = blendOpen_ && belt;
    legendaryBlendHead_->setVisible(belt);
    legendaryBlend_->setVisible(belt);
    showBlend(legendaryBlend_, legendaryBlendHead_);
    legendaryBlend_->setSelected(blendOpen_);
    legendaryDetailBox_->setVisible(!blendOpen_);
    pickBox_->setVisible(blendOpen_);
    fitLegendaryPage();
    if (!blendOpen_) {
        picks_.clear();
        return;
    }
    boardSlot_ = 7;
    refreshPicker();
}

// The rituals or a random line's options fill the page; a line's roll alone stays at its top.
void CraftDialog::fitLegendaryPage() {
    const QWidget* open = legendarySel_ >= 0 && legendarySel_ < static_cast<int>(legendaryHolders_.size()) ? legendaryHolders_[legendarySel_] : nullptr;
    const bool options = std::any_of(legendaryChoices_.begin(), legendaryChoices_.end(), [&](const ChoiceRow& c) { return c.roll->parentWidget() == open; });
    const auto give = [](QVBoxLayout* column, int at, bool all) {   // the column's last item is its empty room
        column->setStretch(at, all ? 1 : 0);
        column->setStretch(column->count() - 1, all ? 0 : 1);
    };
    give(legendaryColumn_, 0, options || blendOpen_);
    give(legendaryDetail_, 1, options);
}
