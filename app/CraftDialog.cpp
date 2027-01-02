#include "CraftDialog.h"
#include "Keywords.h"
#include "CraftBoard.h"
#include "CraftUndo.h"
#include "DpsStrip.h"
#include "GameImages.h"
#include "GearView.h"
#include "Lang.h"
#include "ModDps.h"
#include "Searchable.h"
#include "Theme.h"
#include "ValueSlider.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QCoreApplication>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSettings>
#include <QSlider>
#include <QStackedWidget>
#include <QListWidget>
#include <QStandardItemModel>
#include <QTabBar>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }
std::string ss(const QString& s) { return s.toStdString(); }

// Words the Crafter compares or keeps in English, looked up where one is shown.
[[maybe_unused]] constexpr const char* kWords[] = {
    QT_TRANSLATE_NOOP("CraftDialog", "Empty affix"),          QT_TRANSLATE_NOOP("CraftDialog", "Basic"),
    QT_TRANSLATE_NOOP("CraftDialog", "Advanced"),             QT_TRANSLATE_NOOP("CraftDialog", "Ultimate"),
    // What a legendary's random lines are called where tlidb has no name for them (tlidb_scraper.py).
    QT_TRANSLATE_NOOP("CraftDialog", "Beam Line"),            QT_TRANSLATE_NOOP("CraftDialog", "Cold Damage Line"),
    QT_TRANSLATE_NOOP("CraftDialog", "Fire Damage Line"),     QT_TRANSLATE_NOOP("CraftDialog", "Lightning Damage Line"),
    QT_TRANSLATE_NOOP("CraftDialog", "Focus Skill Level Line"), QT_TRANSLATE_NOOP("CraftDialog", "Focus Skill Slot Line"),
    QT_TRANSLATE_NOOP("CraftDialog", "Max Life or Energy Shield Line"), QT_TRANSLATE_NOOP("CraftDialog", "Max Spell Burst Line"),
    QT_TRANSLATE_NOOP("CraftDialog", "Multistrike Count Line"), QT_TRANSLATE_NOOP("CraftDialog", "Ring Slot Line"),
    QT_TRANSLATE_NOOP("CraftDialog", "Triggered Skill Line"), QT_TRANSLATE_NOOP("CraftDialog", "Random Blessing"),
    QT_TRANSLATE_NOOP("CraftDialog", "Random Elemental Damage"), QT_TRANSLATE_NOOP("CraftDialog", "Random Max/Min Channeled Stacks affix")};

// A game text of one or more lines ("a | b" too) in the app's language, for showing only: a line, a name or one of kWords.
QString shownText(const QString& english) {
    if (lang::english()) return english;
    QStringList lines = english.split('\n');
    for (QString& line : lines) {
        QStringList parts = line.split(" | ");
        for (QString& part : parts) {
            const QString other = lang::text(part);
            part = other == part ? CraftDialog::tr(part.toUtf8()) : other;
        }
        line = parts.join(" | ");
    }
    return lines.join('\n');
}

// "[Name] line | line", a ritual named after a talent, as the picker shows it: the name over its lines.
QString shownRitual(const QString& ritual) {
    static const QRegularExpression named(QStringLiteral("^\\[([^\\]]+)\\]\\s*"));
    const auto m = named.match(ritual);
    if (!m.hasMatch()) return shownText(ritual);
    return shownText(m.captured(1)) + "\n" + shownText(ritual).remove(named).replace(" | ", "\n");
}

// A "Sequence 1|2|6" list entry's kind, beside the line it holds as its data.
constexpr int kSequenceRole = Qt::UserRole + 1;
QString shownSequence(const QString& sequence) {
    for (const char* kind : {QT_TRANSLATE_NOOP("CraftDialog", "Intermediate Sequence"), QT_TRANSLATE_NOOP("CraftDialog", "Advanced Sequence")})
        if (sequence.startsWith(kind)) return CraftDialog::tr(kind) + sequence.mid(static_cast<qsizetype>(std::strlen(kind)));
    return sequence;
}

// A modifier's roll, its line shown in the app's language (not every tab's is translated yet).
RollEditor* lineRoll() {
    auto* roll = new RollEditor;
    roll->showInLanguage();
    return roll;
}

// "(154–220)" or "(-30–-6)": one rolled range.
const QRegularExpression& rangePattern() {
    static const QRegularExpression re(QStringLiteral("\\(\\s*(-?[\\d.]+)\\s*[–-]\\s*(-?[\\d.]+)\\s*\\)"));
    return re;
}

int decimalsOf(const QString& number) {
    const int dot = number.indexOf('.');
    return dot < 0 ? 0 : static_cast<int>(number.size()) - dot - 1;
}

QString formatValue(double v, int decimals) {
    QString s = QString::number(v, 'f', decimals);
    return s;
}

QString looseKey(const QString& s) { return s.toLower().remove(QRegularExpression("[^a-z0-9]")); }

// Tier order from best to worst: "0+" (corroded T0), "0", "1", ...
int tierRank(const std::string& tier) { return tier == "0+" ? -1 : std::atoi(tier.c_str()); }

QString tierName(const std::string& tier) { return "T" + qs(tier); }

// Equipment slot -> gear types that can go there, and the Vorax limb for it.
bool typeFitsSlot(const QString& slot, const QString& type, const nlohmann::json& typeData) {
    const QString s = looseKey(slot);
    auto ends = [&](const char* suffix) { return type.endsWith(suffix); };
    const bool shield = ends("Shield");
    const bool armor = ends("Helmet") || ends("Chest Armor") || ends("Gloves") || ends("Boots") || ends("Belt") ||
                       type == "Necklace" || ends("Ring") || shield;
    bool twoHanded = false;
    for (const auto& b : typeData.value("bases", nlohmann::json::array()))
        if (qs(b.value("category", "")).contains("two", Qt::CaseInsensitive)) twoHanded = true;
    if (s.startsWith("helm")) return ends("Helmet");
    if (s.startsWith("chest")) return ends("Chest Armor");
    if (s.startsWith("glove")) return ends("Gloves");
    if (s.startsWith("boot")) return ends("Boots");
    if (s.startsWith("belt")) return ends("Belt");
    if (s.startsWith("amulet") || s.startsWith("neck")) return type == "Necklace";
    if (s.startsWith("ring")) return ends("Ring");
    if (s.startsWith("main")) return !armor;
    if (s.startsWith("off")) return shield || (!armor && !twoHanded);
    return true;
}

QString voraxSuffixForSlot(const QString& slot) {
    const QString s = looseKey(slot);
    if (s.startsWith("helm")) return "Head";
    if (s.startsWith("chest")) return "Chest";
    if (s.startsWith("glove")) return "Hands";
    if (s.startsWith("boot")) return "Legs";
    if (s.startsWith("belt")) return "Waist";
    if (s.startsWith("amulet") || s.startsWith("neck")) return "Neck";
    if (s.startsWith("ring")) return "Digits";
    return {};
}

std::vector<double> toValues(const nlohmann::json& j) {
    std::vector<double> v;
    if (j.is_array())
        for (const auto& x : j) v.push_back(x.get<double>());
    return v;
}

// A saved line's rolls, none when it has no "values" (an item another program wrote): [] on a const json without the key reads
// past the end, which crashed now and then.
std::vector<double> valuesOf(const nlohmann::json& saved) {
    const auto it = saved.find("values");
    return it != saved.end() ? toValues(*it) : std::vector<double>{};
}

nlohmann::json rollJson(const RollEditor* r) {
    return {{"text", ss(r->text())}, {"values", r->values()}};
}

// Keeps a label's style sheet in step with the theme (Theme.h): the item's picture box, the board's warning.
void styleAs(QLabel* label, std::function<QString()> sheet) {
    theme::onChange(label, [label, sheet] { label->setStyleSheet(sheet()); });
}

QString pictureBoxStyle() {
    const theme::Tokens& t = theme::current();
    return QString("background: %1; border: 1px solid %2; border-radius: %3px;")
        .arg(t.alternate.name(), t.border.name())
        .arg(theme::radiusSmall());
}

QString errorStyle() { return "color: " + theme::current().error.name() + ";"; }

} // namespace

QString craftSlotForType(const QString& type, const nlohmann::json& typeData) {
    if (type.startsWith("Vorax")) {
        for (const char* slot : {"Helmet", "Chest", "Gloves", "Boots", "Belt", "Amulet", "Ring"})
            if (type.endsWith(voraxSuffixForSlot(slot))) return slot;
        return {};
    }
    for (const char* slot : {"Helmet", "Chest", "Gloves", "Boots", "Belt", "Amulet", "Ring", "Main Hand", "Off Hand"})
        if (typeFitsSlot(slot, type, typeData)) return slot;
    return {};
}

void addLegendaryTiers(nlohmann::json& legendaries, const nlohmann::json& tiers) {
    if (!legendaries.is_object() || !tiers.is_object()) return;
    for (auto& [name, legendary] : legendaries.items()) {
        if (!legendary.is_object() || !legendary.contains("lines")) continue;
        for (auto& line : legendary["lines"]) {
            const std::string id = std::to_string(line.value("id", 0LL));
            if (tiers.contains(id) && tiers[id].is_array()) line["lower"] = tiers[id];
        }
    }
}

void addAffixTiers(nlohmann::json& gearTypes, const nlohmann::json& tiers) {
    if (!gearTypes.is_object() || !tiers.is_object()) return;
    for (const auto& [type, sides] : tiers.items()) {
        if (!gearTypes.contains(type) || !sides.is_object()) continue;
        for (const char* side : {"prefixes", "suffixes"}) {
            const auto rows = sides.find(side);
            if (rows == sides.end() || !rows->is_array()) continue;
            nlohmann::json& into = gearTypes[type][side];
            for (const auto& row : *rows) into.push_back(row);
        }
    }
}

std::string legendaryLineText(const nlohmann::json& line, int tier) {
    if (tier == 0 && line.contains("corroded")) return line.value("corroded", "");
    const nlohmann::json lower = line.value("lower", nlohmann::json::array());
    if (tier >= 2 && tier - 2 < static_cast<int>(lower.size())) return lower[static_cast<std::size_t>(tier - 2)].get<std::string>();
    return line.value("text", "");
}

int savedOption(const nlohmann::json& legendary, const nlohmann::json& choice) {
    if (!choice.is_object()) return -1;
    const int index = choice.value("index", -1);
    const std::string group = choice.value("group", "");
    const nlohmann::json variants = legendary.value("variants", nlohmann::json::object());
    const nlohmann::json options = variants.value(group, nlohmann::json::array());
    const int count = static_cast<int>(options.size());
    if (choice.contains("option")) {
        if (index >= 0 && index < count && options[index] == choice["option"]) return index;   // Royal Cycle's read the same
        const auto it = std::find(options.begin(), options.end(), choice["option"]);
        return it != options.end() ? static_cast<int>(it - options.begin()) : index;
    }
    if (legendary.value("pair_ids", nlohmann::json::object()).contains(group)) return index;   // these were always whole
    int line = 0;
    for (int o = 0; o < count; ++o) {
        line += static_cast<int>(qs(options[o].get<std::string>()).split(" | ").size());
        if (index < line) return index < 0 ? index : o;
    }
    return index;
}

QString CraftDialog::affixRoll(bool suffix, int nth) const {
    for (const AffixRow& row : suffix ? suffixes_ : prefixes_)   // a graft can leave a row before it empty
        if (row.family->currentIndex() > 0 && nth-- == 0) return row.roll->text();
    return {};
}

int CraftDialog::legendaryTier(std::size_t i) const {
    return i < legendaryTier_.size() && legendaryTier_[i] ? legendaryTier_[i]->currentData().toInt() : 1;
}

// --- RollEditor ----------------------------------------------------------------------------------

namespace defaultroll {
namespace {
int& stored() {
    static int percent = std::clamp(QSettings().value("defaultRoll", 100).toInt(), 0, 100);
    return percent;
}
}  // namespace

int percent() { return stored(); }

void setPercent(int percent) {
    stored() = std::clamp(percent, 0, 100);
    QSettings().setValue("defaultRoll", stored());
}
}  // namespace defaultroll

// "+1% Fire Damage per (10–12) Strength", "for every (28–30) of ...": the fewer it takes the better, so its best roll is the
// low end (owner's Royal Cycle, 2026-12-25). Not a time ("every (6–8) s", an Activation Medium's): that stays at the top.
static bool lowIsBest(const QString& text, const QRegularExpressionMatch& range) {
    static const QRegularExpression step(QStringLiteral("\\b(per|every)\\s+\\+?$"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression seconds(QStringLiteral("^\\s*s\\b"));
    return step.match(text.left(range.capturedStart())).hasMatch() && !seconds.match(text.mid(range.capturedEnd())).hasMatch();
}

std::vector<double> RollEditor::defaults(const QString& text) {
    std::vector<double> out;
    if (defaultroll::percent() >= 100) {
        bool any = false;   // none: every range is at its top
        for (auto it = rangePattern().globalMatch(text); it.hasNext();) {
            const auto m = it.next();
            const double a = m.captured(1).toDouble(), b = m.captured(2).toDouble();
            const bool low = lowIsBest(text, m);
            any = any || low;
            out.push_back(low ? std::min(a, b) : std::max(a, b));
        }
        return any ? out : std::vector<double>();
    }
    for (auto it = rangePattern().globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        double lo = m.captured(1).toDouble(), hi = m.captured(2).toDouble();
        if (lo > hi) std::swap(lo, hi);
        const double step = std::pow(10.0, -std::max(decimalsOf(m.captured(1)), decimalsOf(m.captured(2))));
        const int percent = lowIsBest(text, m) ? 100 - defaultroll::percent() : defaultroll::percent();
        out.push_back(lo + std::round((hi - lo) * percent / 100.0 / step) * step);
    }
    return out;
}

std::vector<double> RollEditor::newRolls(const QString& text) {
    std::vector<double> out = defaults(text);
    if (out.empty())
        for (auto it = rangePattern().globalMatch(text); it.hasNext();) {
            const auto m = it.next();
            out.push_back(std::max(m.captured(1).toDouble(), m.captured(2).toDouble()));
        }
    return out;
}

std::vector<double> RollEditor::inRange(const QString& text, const std::vector<double>& values) {
    std::vector<double> out;
    for (auto it = rangePattern().globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        const auto [lo, hi] = std::minmax({m.captured(1).toDouble(), m.captured(2).toDouble()});
        out.push_back(std::clamp(out.size() < values.size() ? values[out.size()] : hi, lo, hi));
    }
    return out;
}

RollEditor::RollEditor(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    preview_ = new keywords::Label;
    preview_->setWordWrap(true);
    preview_->setMinimumWidth(360);   // else its height is worked out for a sliver of width: tall gaps round one line
    auto* line = new QHBoxLayout;
    line->addWidget(preview_, 1);
    dps_ = new ModDpsLabel;
    line->addWidget(dps_, 0, Qt::AlignTop);
    layout->addLayout(line);
    dps_->clearValue();
    grid_ = new QGridLayout;
    layout->addLayout(grid_);
}

QString RollEditor::resolved() const { return resolve(text_, values_); }

void RollEditor::setDps(const ModDpsValue& value) {
    if (text_.isEmpty()) dps_->clearValue();
    else dps_->setValue(value);
}

QString RollEditor::resolve(const QString& text, const std::vector<double>& values) {
    QString out;
    qsizetype last = 0;
    std::size_t i = 0;
    auto it = rangePattern().globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        const int decimals = std::max(decimalsOf(m.captured(1)), decimalsOf(m.captured(2)));
        out += text.mid(last, m.capturedStart() - last);
        out += formatValue(i < values.size() ? values[i] : std::max(m.captured(1).toDouble(), m.captured(2).toDouble()), decimals);
        last = m.capturedEnd();
        ++i;
    }
    return out + text.mid(last);
}

QString RollEditor::ranged() const {
    QString out;
    qsizetype last = 0;
    std::size_t i = 0;
    auto it = rangePattern().globalMatch(text_);
    while (it.hasNext()) {
        const auto m = it.next();
        const int decimals = std::max(decimalsOf(m.captured(1)), decimalsOf(m.captured(2)));
        double lo = m.captured(1).toDouble(), hi = m.captured(2).toDouble();
        if (lo > hi) std::swap(lo, hi);
        out += text_.mid(last, m.capturedStart() - last);
        out += QString("%1(%2-%3)").arg(formatValue(i < values_.size() ? values_[i] : hi, decimals), formatValue(lo, decimals),
                                        formatValue(hi, decimals));
        last = m.capturedEnd();
        ++i;
    }
    return out + text_.mid(last);
}

void RollEditor::setText(const QString& text) {
    if (text == text_ && !text.isEmpty()) refreshPreview();
    else setText(text, defaults(text));
}

// One slider per range; a range with no value is at its top.
void RollEditor::setText(const QString& text, const std::vector<double>& values) {
    // The same lines again (an editor refreshing after this one's own change): move the sliders, keep the widgets. A
    // slider deleted inside its own valueChanged leaves its auto-repeat timer firing at freed memory (the Pact page
    // crashed so when a Fate's roll was changed).
    if (text == text_ && !text.isEmpty()) {
        int row = 0;
        auto it = rangePattern().globalMatch(text);
        while (it.hasNext()) {
            const auto m = it.next();
            QLayoutItem* sliderItem = grid_->itemAtPosition(row, 0);
            QLayoutItem* labelItem = grid_->itemAtPosition(row, 1);
            auto* slider = sliderItem ? qobject_cast<QSlider*>(sliderItem->widget()) : nullptr;
            auto* label = labelItem ? qobject_cast<QLabel*>(labelItem->widget()) : nullptr;
            const std::size_t index = static_cast<std::size_t>(row++);
            if (!slider || !label || index >= values_.size()) continue;
            double lo = m.captured(1).toDouble(), hi = m.captured(2).toDouble();
            if (lo > hi) std::swap(lo, hi);
            const int decimals = std::max(decimalsOf(m.captured(1)), decimalsOf(m.captured(2)));
            const double step = std::pow(10.0, -decimals);
            values_[index] = std::clamp(index < values.size() ? values[index] : hi, lo, hi);
            const QSignalBlocker quiet(slider);
            slider->setValue(static_cast<int>(std::lround((values_[index] - lo) / step)));
            label->setText(tr("%1  (%2 to %3)").arg(formatValue(values_[index], decimals), formatValue(lo, decimals),
                                                          formatValue(hi, decimals)));
        }
        refreshPreview();
        return;
    }
    text_ = text;
    values_.clear();
    // Old widgets go once control returns to the event loop: one of them may be the slider whose change led here.
    while (QLayoutItem* child = grid_->takeAt(0)) {
        if (QWidget* w = child->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete child;
    }
    int row = 0;
    auto it = rangePattern().globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        double lo = m.captured(1).toDouble(), hi = m.captured(2).toDouble();
        if (lo > hi) std::swap(lo, hi);
        const int decimals = std::max(decimalsOf(m.captured(1)), decimalsOf(m.captured(2)));
        const double step = std::pow(10.0, -decimals);
        const std::size_t index = values_.size();
        const double value = std::clamp(index < values.size() ? values[index] : hi, lo, hi);
        values_.push_back(value);

        auto* slider = new QSlider(Qt::Horizontal);
        slider->setRange(0, static_cast<int>(std::lround((hi - lo) / step)));
        slider->setValue(static_cast<int>(std::lround((value - lo) / step)));
        auto* label = new QLabel(tr("%1  (%2 to %3)").arg(formatValue(value, decimals), formatValue(lo, decimals),
                                                                formatValue(hi, decimals)));
        grid_->addWidget(slider, row, 0);
        grid_->addWidget(label, row, 1);
        connect(slider, &QSlider::valueChanged, this, [this, index, lo, hi, step, decimals, label](int pos) {
            values_[index] = lo + pos * step;
            label->setText(tr("%1  (%2 to %3)").arg(formatValue(values_[index], decimals),
                                                          formatValue(lo, decimals), formatValue(hi, decimals)));
            refreshPreview();
            emit changed();
        });
        ++row;
    }
    refreshPreview();
}

void RollEditor::showInLanguage() {
    if (!lang::english())
        setPreviewFormat([](const QString& text, const std::vector<double>& values) { return lang::text(resolve(text, values)); });
}

void RollEditor::refreshPreview() {
    preview_->setText(text_.isEmpty() ? QString() : format_ ? format_(text_, values_) : resolved());
    if (text_.isEmpty()) dps_->clearValue();
}

// --- CraftDialog ---------------------------------------------------------------------------------

CraftDialog::CraftDialog(const CraftData& data, const QString& slot, nlohmann::json item, QWidget* parent, bool cardOnly)
    : QDialog(parent), data_(data), slot_(slot), item_(std::move(item)), cardOnly_(cardOnly) {
    auto searchable = [this](QComboBox* box) {
        if (!cardOnly_) makeSearchable(box);   // its completer is slow to make
    };
    setWindowTitle(tr("Craft item: %1").arg(QCoreApplication::translate("GearEditor", slot.toUtf8())));
    resize(1280, 860);
    auto* outer = new QVBoxLayout(this);

    auto* head = headForm_ = new QFormLayout;
    kind_ = new QComboBox;
    kind_->addItems({tr("Crafted"), tr("Vorax limb"), tr("Legendary")});
    head->addRow(tr("Item"), kind_);
    type_ = new QComboBox;
    head->addRow(tr("Gear type"), type_);
    base_ = new QComboBox;
    searchable(base_);
    head->addRow(tr("Base"), base_);
    ilvl_ = new QComboBox;
    ilvl_->addItem(tr("82 (up to T2)"), 82);
    ilvl_->addItem(tr("86+ (up to T1)"), 86);
    ilvl_->addItem(tr("100, Priceless (T0, Ultimate affixes)"), 100);
    ilvl_->setCurrentIndex(2);
    head->addRow(tr("Item level"), ilvl_);
    addHeadRows();
    // The top (owner, 2026-10-31): on the left, over the slots, the item's picture, name, and item level and slot (the
    // picture shows the item's card in the Details view on hover); on the right, over the picker, item level and
    // corrosion.
    auto* top = new QHBoxLayout;
    auto* headerBox = new QWidget;
    headerBox->setFixedWidth(472);
    auto* header = new QHBoxLayout(headerBox);
    header->setContentsMargins(18, 0, 0, 0);
    itemPicture_ = new QLabel;
    itemPicture_->setFixedSize(84, 84);
    itemPicture_->setAlignment(Qt::AlignCenter);
    styleAs(itemPicture_, pictureBoxStyle);
    itemPicture_->installEventFilter(this);
    header->addWidget(itemPicture_);
    auto* nameColumn = new QVBoxLayout;
    nameColumn->setSpacing(2);
    nameColumn->addStretch();
    itemName_ = new QLabel;
    QFont nameFont = itemName_->font();
    nameFont.setPointSizeF(nameFont.pointSizeF() * 1.35);
    nameFont.setBold(true);
    itemName_->setFont(nameFont);
    itemName_->setWordWrap(true);
    nameColumn->addWidget(itemName_);
    addNameRows(nameColumn);
    nameColumn->addStretch();
    header->addLayout(nameColumn, 1);
    top->addWidget(headerBox);
    auto* formBox = new QWidget;
    formBox->setLayout(head);
    top->addWidget(formBox, 1, Qt::AlignVCenter);
    outer->addLayout(top);
    previewPopup_ = new ItemCardPopup(this);
    previewPopup_->setDetails(true);

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    auto* content = new QWidget;
    body_ = new QVBoxLayout(content);
    scroll->setWidget(content);
    outer->addWidget(scroll, 1);

    // Crafted / Vorax page.
    affixPage_ = new QWidget;
    auto* affixLayout = new QVBoxLayout(affixPage_);
    // Organ grafts (Vorax limbs): up to 2 lines of one legendary, each on the affix slot it rolled on. The board's
    // Organ Grafts tab picks them (owner, 2026-10-31); these lists hold the choice out of sight, and each graft's
    // Corroded box and roll sit on its detail page (10, 11).
    organPage_ = new QWidget;
    organPage_->setVisible(false);
    auto* organForm = new QVBoxLayout(organPage_);
    organLegendary_ = new QComboBox;
    organForm->addWidget(organLegendary_);
    for (int i = 0; i < 2; ++i) {
        organLine_[i] = new QComboBox;
        organRoll_[i] = lineRoll();
        organCorroded_[i] = new QCheckBox(tr("Corroded by the limb's corrosion"));
        organSlot_[i] = new QComboBox;
        for (int s = 0; s < 3; ++s) organSlot_[i]->addItem(tr("Prefix %1").arg(s + 1), QString("prefix:%1").arg(s));
        for (int s = 0; s < 3; ++s) organSlot_[i]->addItem(tr("Suffix %1").arg(s + 1), QString("suffix:%1").arg(s));
        organSlot_[i]->setCurrentIndex(i);
        organForm->addWidget(organLine_[i]);
        organForm->addWidget(organSlot_[i]);
    }
    affixLayout->addWidget(organPage_);
    // The game's crafting screen (owner's screenshots, 2026-10-31): the item's slots on the left in its card's order
    // (Base Affix, TOWER Sequence, Blending, Pre-fix, Suffix), each a strip of its tier's colour with the tier box and
    // its line, or "Empty affix"; on the right the selected slot's picker. An affix slot shows its side's affixes under
    // Basic / Advanced / Ultimate tabs at the tier picked in "Tier:", greyed with the game's reason when it cannot be
    // added; a Sequence slot the weapon type's Intermediate and Advanced Sequences; a Blending slot the medium, core and
    // aromatic talents; a base affix slot the type's base affixes (its Corrosion Base ones after a Mutation). Under the
    // tabs, the chosen line's corrosion upgrade and roll. Each affix slot is still an AffixRow (its family and tier lists
    // are kept out of sight), so saving and loading are unchanged.
    auto* board = new QHBoxLayout;
    auto* slotColumn = new QVBoxLayout;
    slotColumn->setSpacing(6);
    auto* hiddenFamilies = new QWidget;   // the rows' family and tier lists: data only
    hiddenFamilies->setVisible(false);
    auto* hiddenLayout = new QVBoxLayout(hiddenFamilies);
    slotDetail_ = new QStackedWidget;
    auto boldHead = [](double scale = 1.1) {
        auto* l = new QLabel;
        QFont f = l->font();
        f.setPointSizeF(f.pointSizeF() * scale);
        l->setFont(f);
        return l;
    };
    auto addSlot = [&](int slot) {
        auto* tile = new BoardSlot;
        connect(tile, &BoardSlot::clicked, this, [this, slot] { selectSlot(slot); });
        slotButtons_[slot] = tile;
        slotColumn->addWidget(tile);
    };
    // The base affixes (Priceless gear), TOWER Sequence (weapons) and Blending (belts) slots come first, as on the card.
    baseHead_ = boldHead();
    slotColumn->addWidget(baseHead_);
    addSlot(8);
    addSlot(9);
    for (const auto& [extraSlot, extraHead] : {std::pair{6, &sequenceHead_}, std::pair{7, &blendHead_}}) {
        *extraHead = boldHead();
        slotColumn->addWidget(*extraHead);
        addSlot(extraSlot);
    }
    for (auto [side, rows] : {std::pair{0, &prefixes_}, std::pair{1, &suffixes_}}) {
        sideHead_[side] = boldHead();
        slotColumn->addWidget(sideHead_[side]);
        for (int i = 0; i < 3; ++i) {
            AffixRow row{new QComboBox, new QComboBox, new QComboBox, lineRoll(), new QLabel};
            hiddenLayout->addWidget(row.family);
            hiddenLayout->addWidget(row.tier);
            addSlot(side * 3 + i);
            // The slot's corrosion upgrade and roll, shown when it is selected.
            auto* detail = new QWidget;
            auto* detailLayout = new QVBoxLayout(detail);
            detailLayout->setContentsMargins(0, 0, 0, 0);
            auto* line = new QHBoxLayout;
            line->addWidget(row.upgrade);
            line->addWidget(row.label, 1);
            detailLayout->addLayout(line);
            detailLayout->addWidget(row.roll);
            slotDetail_->addWidget(detail);
            rows->push_back(row);
        }
    }
    // Pages 6 and 7: the Sequence's and the blend's rolls (moved here from the legendary box; see placeExtraRolls).
    for (QVBoxLayout** home : {&towerRollBoard_, &blendRollBoard_}) {
        auto* page = new QWidget;
        *home = new QVBoxLayout(page);
        (*home)->setContentsMargins(0, 0, 0, 0);
        slotDetail_->addWidget(page);
    }
    // Pages 8 and 9: the base affixes' rolls (see placeBaseRolls).
    for (QVBoxLayout*& home : baseRollPage_) {
        auto* page = new QWidget;
        home = new QVBoxLayout(page);
        home->setContentsMargins(0, 0, 0, 0);
        slotDetail_->addWidget(page);
    }
    // Pages 10 and 11: the grafts' Corroded boxes and rolls.
    for (int i = 0; i < 2; ++i) {
        auto* page = new QWidget;
        auto* layout = new QVBoxLayout(page);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(organCorroded_[i]);
        layout->addWidget(organRoll_[i]);
        slotDetail_->addWidget(page);
    }
    slotColumn->addStretch();
    auto* slotBox = new QWidget;
    slotBox->setLayout(slotColumn);
    slotBox->setFixedWidth(440);
    board->addWidget(slotBox);
    auto* pickColumn = new QVBoxLayout;
    libraryTabs_ = new QTabBar;
    libraryTabs_->setExpanding(true);
    QFont tabFont = libraryTabs_->font();
    tabFont.setPointSizeF(tabFont.pointSizeF() * 1.12);
    libraryTabs_->setFont(tabFont);
    pickColumn->addWidget(libraryTabs_);
    // Under the tabs: the chosen line's corrosion upgrade and roll, and emptying the slot.
    detailBox_ = new QFrame;
    static_cast<QFrame*>(detailBox_)->setFrameShape(QFrame::StyledPanel);
    auto* detailColumn = new QVBoxLayout(detailBox_);
    detailColumn->addWidget(slotDetail_);
    emptySlot_ = new QPushButton(tr("Remove this slot's affix"));
    detailColumn->addWidget(emptySlot_, 0, Qt::AlignRight);
    pickColumn->addWidget(detailBox_);
    boardHint_ = boldHead(1.05);
    boardHint_->setAlignment(Qt::AlignHCenter);
    pickColumn->addWidget(boardHint_);
    tierBar_ = new TierBar;
    pickColumn->addWidget(tierBar_);
    buildOrganChooser(pickColumn);
    pickArea_ = new QScrollArea;
    pickArea_->setWidgetResizable(true);
    pickArea_->setFrameShape(QFrame::NoFrame);
    pickArea_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    pickArea_->setMinimumHeight(220);
    auto* pickHolder = new QWidget;
    pickLayout_ = new QVBoxLayout(pickHolder);
    pickLayout_->setSpacing(8);
    pickLayout_->setContentsMargins(0, 0, 6, 0);
    pickLayout_->addStretch();
    pickArea_->setWidget(pickHolder);
    pickColumn->addWidget(pickArea_, 1);
    boardWarning_ = new QLabel;
    styleAs(boardWarning_, errorStyle);
    boardWarning_->setAlignment(Qt::AlignHCenter);
    boardWarning_->setWordWrap(true);
    pickColumn->addWidget(boardWarning_);
    board->addLayout(pickColumn, 1);
    affixLayout->addLayout(board, 1);
    affixLayout->addWidget(hiddenFamilies);
    connect(libraryTabs_, &QTabBar::currentChanged, this, [this] {
        if (!tabsUpdating_) refreshBoard();
    });
    connect(tierBar_, &TierBar::tierChosen, this, [this](const std::string& tier) {
        tierChoice_ = tier;
        // A filled slot takes the tier straight away, when its affix has it.
        if (boardSlot_ < 6) {
            AffixRow& row = rowAt(boardSlot_);
            if (const int i = row.tier->findData(qs(tier)); row.family->currentIndex() > 0 && i >= 0) {
                row.tier->setCurrentIndex(i);
                updateRoll(row);
            }
        }
        refreshBoard();
    });
    connect(emptySlot_, &QPushButton::clicked, this, [this] {
        if (boardSlot_ == 6) tower_->setCurrentIndex(0);
        else if (boardSlot_ == 7) blending_->setCurrentIndex(0);
        else if (boardSlot_ >= 8) {
            const std::size_t i = boardSlot_ - 8;
            if (i >= baseAffixes_.size()) return;
            QWidget* holder = baseAffixes_[i]->parentWidget();
            baseAffixes_.erase(baseAffixes_.begin() + i);
            holder->hide();
            holder->deleteLater();
            placeBaseRolls();
            updateSummary();
        } else if (const int g = graftAt(boardSlot_); g >= 0) {
            organLine_[g]->setCurrentIndex(0);
        } else setAffix(boardSlot_, 0);
    });
    // Under both pages: legendary belts take blends too, legendary weapons no TOWER Sequence (owner).
    extraBox_ = new QGroupBox(tr("Blending (belts) and TOWER Sequence (weapons)"));
    auto* extra = extraForm_ = new QFormLayout(extraBox_);
    blending_ = new QComboBox;
    searchable(blending_);
    blendingRoll_ = lineRoll();
    extra->addRow(tr("Blending Ritual"), blending_);
    for (auto [home, roll] : {std::pair{&blendRollHome_, blendingRoll_}}) {
        auto* holder = new QWidget;
        *home = new QVBoxLayout(holder);
        (*home)->setContentsMargins(0, 0, 0, 0);
        (*home)->addWidget(roll);
        extra->addRow("", holder);
    }
    tower_ = new QComboBox;
    searchable(tower_);
    towerRoll_ = lineRoll();
    extra->addRow(tr("TOWER Sequence"), tower_);
    for (auto [home, roll] : {std::pair{&towerRollHome_, towerRoll_}}) {
        auto* holder = new QWidget;
        *home = new QVBoxLayout(holder);
        (*home)->setContentsMargins(0, 0, 0, 0);
        (*home)->addWidget(roll);
        extra->addRow("", holder);
    }

    body_->addWidget(affixPage_, 1);

    // Legendary page.
    legendaryPage_ = new QWidget;
    auto* legendaryForm = new QFormLayout(legendaryPage_);
    legendary_ = new QComboBox;
    searchable(legendary_);
    legendaryForm->addRow(tr("Legendary"), legendary_);
    // The same board as crafted gear (owner, 2026-10-31): the legendary's lines on the left in the game's order, the
    // base's own line plain and the rest with a T1 box (T0 when corroded); the chosen line's rolls, Corroded box and,
    // for a random line, which one it rolled, on the right. Legendaries are not crafted in game, so every line can be
    // set freely.
    auto* legendaryBoard = new QHBoxLayout;
    auto* legendarySlots = new QWidget;
    legendarySlots->setFixedWidth(400);
    legendarySlotsLayout_ = new QVBoxLayout(legendarySlots);
    legendarySlotsLayout_->setContentsMargins(0, 0, 0, 0);
    legendaryBoard->addWidget(legendarySlots, 0, Qt::AlignTop);
    auto* legendaryDetail = new QVBoxLayout;
    legendaryDetailHint_ = new QLabel;
    legendaryDetail->addWidget(legendaryDetailHint_);
    legendaryLines_ = new QVBoxLayout;
    legendaryDetail->addLayout(legendaryLines_);
    legendaryDetail->addStretch();
    legendaryBoard->addLayout(legendaryDetail, 1);
    legendaryForm->addRow(legendaryBoard);
    legendaryMutationBox_ = new QWidget;
    auto* mutationForm = new QFormLayout(legendaryMutationBox_);
    legendaryMutation_ = new QComboBox;
    searchable(legendaryMutation_);
    legendaryMutationRoll_ = lineRoll();
    mutationForm->addRow(tr("Corrosion Base (Mutation)"), legendaryMutation_);
    mutationForm->addRow("", legendaryMutationRoll_);
    legendaryForm->addRow(legendaryMutationBox_);
    legendaryAemberBox_ = new QWidget;
    auto* aemberForm = new QFormLayout(legendaryAemberBox_);
    for (int i = 0; i < 4; ++i) {
        auto* pick = new QComboBox;
        searchable(pick);
        auto* roll = lineRoll();
        aemberForm->addRow(tr("Aember Base %1").arg(i + 1), pick);
        aemberForm->addRow("", roll);
        aemberPick_.push_back(pick);
        aemberRoll_.push_back(roll);
    }
    legendaryForm->addRow(legendaryAemberBox_);
    body_->addWidget(legendaryPage_, 1);
    body_->addWidget(extraBox_);

    summary_ = new QLabel(this);   // not shown: the picture's hover card shows the item (owner, 2026-10-31)
    summary_->hide();
    if (!cardOnly_) addButtons(outer);

    connect(kind_, &QComboBox::currentIndexChanged, this, [this] {
        if (!loading_) fillTypes();
    });
    connect(type_, &QComboBox::currentIndexChanged, this, [this] {
        if (!loading_) typeChanged();
    });
    connect(ilvl_, &QComboBox::currentIndexChanged, this, [this] {
        if (loading_) return;
        // Below item level 100 there are no base affixes (a Mutation's Corrosion Base stays).
        const bool mutation = corrosion_->currentData().toString() == "mutation";
        while (ilvl_->currentData().toInt() < 100 && !mutation && !baseAffixes_.empty()) {
            delete baseAffixes_.back()->parentWidget();
            baseAffixes_.pop_back();
        }
        refreshAffixChoices();
    });
    connect(corrosion_, &QComboBox::currentIndexChanged, this, [this] {
        if (loading_) return;
        // Mutation replaces the base affixes with a single Corrosion Base affix.
        for (RollEditor* r : baseAffixes_) delete r->parentWidget();
        baseAffixes_.clear();
        refreshAffixChoices();
        refreshLegendaryCorrosion();
    });
    for (std::vector<AffixRow>* rows : {&prefixes_, &suffixes_}) {
        for (std::size_t i = 0; i < rows->size(); ++i) {
            AffixRow* row = &(*rows)[i];
            connect(row->family, &QComboBox::currentIndexChanged, this, [this, row] {
                if (loading_) return;
                refreshTiers(*row);
                refreshAffixChoices();
            });
            connect(row->tier, &QComboBox::currentIndexChanged, this, [this, row] {
                if (!loading_) updateRoll(*row);
            });
            connect(row->upgrade, &QComboBox::currentIndexChanged, this, [this, row] {
                if (loading_) return;
                updateRoll(*row);
                refreshAffixChoices();
            });
            connect(row->roll, &RollEditor::changed, this, &CraftDialog::updateSummary);
        }
    }
    connect(blending_, &QComboBox::currentIndexChanged, this, [this] {
        blendingRoll_->setText(blending_->currentData().toString());
        updateSummary();
    });
    connect(tower_, &QComboBox::currentIndexChanged, this, [this] {
        towerRoll_->setText(tower_->currentData().toString());
        updateSummary();
    });
    connect(organLegendary_, &QComboBox::currentIndexChanged, this, [this] {
        if (loading_) return;
        fillOrganLines();
        refreshAffixChoices();
    });
    for (int i = 0; i < 2; ++i)
        connect(organLine_[i], &QComboBox::currentIndexChanged, this, [this, i] {
            organRoll_[i]->setText(organText(i));
            updateSummary();
        });
    for (int i = 0; i < 2; ++i)
        connect(organCorroded_[i], &QCheckBox::toggled, this, [this, i] {
            organRoll_[i]->setText(organText(i));
            if (!loading_) refreshAffixChoices();
        });
    connect(legendary_, &QComboBox::currentIndexChanged, this, [this] {
        if (!loading_) fillLegendaryLines();
    });
    connect(legendaryMutation_, &QComboBox::currentIndexChanged, this, [this] {
        legendaryMutationRoll_->setText(legendaryMutation_->currentData().toString());
        updateSummary();
    });
    for (std::size_t i = 0; i < aemberPick_.size(); ++i) {
        connect(aemberPick_[i], &QComboBox::currentIndexChanged, this, [this, i] {
            aemberRoll_[i]->setText(aemberPick_[i]->currentData().toString());
            updateSummary();
        });
        connect(aemberRoll_[i], &RollEditor::changed, this, &CraftDialog::updateSummary);
    }

    readItem();
}

// The top's last rows: Corrosion, and Energy on gear that has some.
void CraftDialog::addHeadRows() {
    corrosion_ = new QComboBox;
    headForm_->addRow(tr("Corrosion"), corrosion_);
    if (cardOnly_ || !(gearenergy::holds({{"slot", ss(slot_)}}) || item_.value("energy", 0) > 0)) return;
    energy_ = new ValueSlider;
    energy_->setObjectName("craftEnergy");
    energy_->setToolTip(tr("The item's Energy, as shown on its tooltip"));
    headForm_->addRow(tr("Energy"), energy_);
    connect(energy_, &ValueSlider::changed, this, [this](int energy) {
        setEnergy(energy);
        if (dpsStrip_) dpsStrip_->schedule();
        refreshModDps();
        undo_->note();
    });
}

void CraftDialog::setEnergy(int energy) {
    if (energy > 0) item_["energy"] = energy;
    else item_.erase("energy");
    if (energy_ && energy_->value() != energy) energy_->setValue(energy);
}

// A base that holds more or less (a two-handed weapon): an item at its most stays there, any other keeps what it has.
void CraftDialog::refreshEnergy(bool first) {
    if (!energy_ || (energyMost_ == 0 && !first)) return;   // still being read
    const int most = gearenergy::most(data_, {{"slot", ss(slot_)}, {"craft", craftJson()}});
    const int now = item_.value("energy", 0);
    if (first) energy_->setRange(0, std::max(most, now));   // as saved
    else if (most != energyMost_) {
        const bool full = now == energyMost_;
        energy_->setRange(0, most);
        setEnergy(full ? most : std::min(now, most));
    }
    energyMost_ = most;
    if (energy_->value() != item_.value("energy", 0)) energy_->setValue(item_.value("energy", 0));
}

// The constructor's last step: the item as it was saved, on the boards.
void CraftDialog::readItem() {
    const nlohmann::json craft = item_.value("craft", nlohmann::json::object());
    if (cardOnly_)
        for (const char* side : {"prefixes", "suffixes"})
            for (const auto& a : craft.value(side, nlohmann::json::array())) cardFamilies_.insert(a.value("family", 0LL));
    if (!craft.empty()) loadCraft(craft);
    else fillTypes();
    if (cardOnly_) return;
    refreshEnergy(true);
    openFirstSlot();
    undo_->reset();
}

// The last of the window to be built: Undo and Redo (CraftUndo) on the left of the OK / Cancel row, and the lists' widths.
void CraftDialog::addButtons(QVBoxLayout* outer) {
    // A list is not as wide as its longest entry: a belt's Blending Rituals made the page wider than the window, and a
    // legendary line's Corroded box, at its right, was out of sight (a tester, 2026-12-10).
    for (QComboBox* box : findChildren<QComboBox*>()) {
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(14);
    }
    undo_ = new CraftUndo(this, [this] { return nlohmann::json{{"craft", craftJson(true)}, {"energy", item_.value("energy", 0)}}; },
                          [this](const nlohmann::json& was) {
        const int slot = boardSlot_;
        loadCraft(was["craft"]);
        setEnergy(was["energy"].get<int>());
        showLost({});
        selectSlot(slot);
    });
    auto* row = new QHBoxLayout;
    row->addWidget(undo_->buttons());
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    row->addWidget(buttons, 1);
    outer->addLayout(row);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

// The first empty slot, or the first one.
void CraftDialog::openFirstSlot() {
    int first = 0;
    for (int s = 5; s >= 0; --s)
        if (rowAt(s).family->currentIndex() <= 0 && graftAt(s) < 0) first = s;
    selectSlot(first);
}

QString CraftDialog::typeKey() const { return type_->currentData().toString(); }
QString CraftDialog::legendaryKey() const { return legendary_->currentData().toString(); }
QString CraftDialog::itemKey() const {
    const int kind = kind_->currentIndex();
    return kind == 2 ? legendaryKey() : kind == 1 ? typeKey() : base_->currentData().toString();
}
bool CraftDialog::advancedSequence() const { return tower_->currentData(kSequenceRole).toString().startsWith("Advanced"); }

const nlohmann::json* CraftDialog::typeData() const {
    const std::string type = ss(typeKey());
    const nlohmann::json& pool = kind_->currentIndex() == 1 ? data_.vorax : data_.gearTypes;
    return pool.contains(type) ? &pool[type] : nullptr;
}

// Corrosion outcomes differ between crafted gear and Vorax limbs (owner).
void CraftDialog::fillCorrosion() {
    const QString current = corrosion_->currentData().toString();
    corrosion_->clear();
    corrosion_->addItem(tr("Not corroded"), "none");
    if (kind_->currentIndex() == 1) {
        corrosion_->addItem(tr("Festered (corroded only)"), "festered");
        corrosion_->addItem(tr("Hyperplastic (1 affix +1-2 tiers)"), "hyperplastic");
        corrosion_->addItem(tr("Limb-Stitched (2 affixes +1-2 tiers)"), "stitched");
        corrosion_->addItem(tr("Metamorphosized (all prefixes +1-2 tiers)"), "metamorphosized");
        corrosion_->addItem(tr("Derived (all suffixes +1-2 tiers)"), "derived");
    } else {
        corrosion_->addItem(tr("Void or Chaos (corroded, values only)"), "void");
        corrosion_->addItem(tr("Arrogance (1 affix +1 tier)"), "arrogance");
        corrosion_->addItem(tr("Desecration (2 affixes +1 tier)"), "desecration");
        corrosion_->addItem(tr("Mutation (base affixes become 1 Corrosion Base)"), "mutation");
        // First Aember (this season's gloves, tlidb): its Mutations add Aember Bases (up to 4) and its Desecration turns
        // it into a random Matchless Legendary Glove that keeps them; a corroded First Aember also upgrades 3 lines.
        if (kind_->currentIndex() == 2) corrosion_->addItem(tr("Made from First Aember (Aember Bases, up to 3 affixes +1 tier)"), "aember");
    }
    corrosion_->setCurrentIndex(std::max(0, corrosion_->findData(current)));
}

// Gear types for this slot; legendaries are listed from those types' legendaries.
void CraftDialog::fillTypes() {
    const bool wasLoading = loading_;
    loading_ = true;
    const int kind = kind_->currentIndex();
    fillCorrosion();
    affixPage_->setVisible(kind != 2);
    legendaryPage_->setVisible(kind == 2);
    // Only Item level and Corrosion on top (owner, 2026-10-31): the New item wizard picks the kind, type and base, and
    // the header shows them. A legendary has no item level choice.
    headForm_->setRowVisible(kind_, false);
    headForm_->setRowVisible(type_, false);
    headForm_->setRowVisible(base_, false);
    headForm_->setRowVisible(ilvl_, kind != 2);
    extraForm_->setRowVisible(tower_, kind != 2);
    extraForm_->setRowVisible(towerRoll_, kind != 2);
    type_->clear();
    legendary_->clear();
    if (kind == 1) {
        const QString limb = voraxSuffixForSlot(slot_);
        for (auto it = data_.vorax.begin(); it != data_.vorax.end(); ++it)
            if (!limb.isEmpty() && qs(it.key()).endsWith(": " + limb)) type_->addItem(lang::name(qs(it.key())), qs(it.key()));
    } else {
        std::set<std::string> legendarySlugs;
        for (auto it = data_.gearTypes.begin(); it != data_.gearTypes.end(); ++it) {
            if (!typeFitsSlot(slot_, qs(it.key()), *it)) continue;
            type_->addItem(lang::name(qs(it.key())), qs(it.key()));
            for (const auto& slug : it->value("legendaries", nlohmann::json::array())) legendarySlugs.insert(slug);
        }
        QStringList names;
        for (const auto& l : data_.legendaries)
            if (legendarySlugs.contains(l.value("slug", "")) && !l.value("variants", nlohmann::json::object()).empty())
                names << qs(l.value("name", ""));
        names.sort();
        for (const QString& n : names) legendary_->addItem(lang::name(n), n);
    }
    loading_ = wasLoading;
    if (!loading_) {
        typeChanged();
        fillLegendaryLines();
    }
}

void CraftDialog::typeChanged() {
    const bool wasLoading = loading_;
    loading_ = true;
    base_->clear();
    blending_->clear();
    tower_->clear();
    for (RollEditor* r : baseAffixes_) delete r->parentWidget();   // now: see fillLegendaryLines
    baseAffixes_.clear();
    const nlohmann::json* t = typeData();
    const QString type = typeKey();
    if (t) {
        for (const auto& b : t->value("bases", nlohmann::json::array()))
            base_->addItem(tr("%1  (lv %2)").arg(lang::name(qs(b.value("name", "")))).arg(b.value("level", 1)), qs(b.value("name", "")));
        base_->setCurrentIndex(base_->count() - 1);   // the highest base is usually the one wanted
    }
    blending_->addItem(tr("(None)"), QString());
    if (looseKey(slot_).startsWith("belt"))
        for (const auto& b : data_.crafting["blending"]) blending_->addItem(shownText(qs(b.get<std::string>())), qs(b.get<std::string>()));
    tower_->addItem(tr("(None)"), QString());
    for (const auto& s : data_.crafting["tower_sequence"]) {
        const auto& gear = s["gear"];
        if (std::find(gear.begin(), gear.end(), ss(type)) == gear.end()) continue;
        const QString sequence = qs(s.value("sequence", "")), text = qs(s.value("text", ""));
        tower_->addItem(shownSequence(sequence) + ": " + shownText(text), text);
        tower_->setItemData(tower_->count() - 1, sequence, kSequenceRole);
    }
    if (kind_->currentIndex() == 2) {
        tower_->clear();
        tower_->addItem(tr("(None)"), QString());
    }
    blending_->setEnabled(blending_->count() > 1);
    tower_->setEnabled(tower_->count() > 1);
    // Crafted gear and Vorax limbs show the Sequence and Blending as slots on the board; a legendary in this box.
    extraBox_->setVisible(kind_->currentIndex() == 2 && (blending_->count() > 1 || tower_->count() > 1));
    placeExtraRolls();
    blendingRoll_->setText({});
    towerRoll_->setText({});
    for (std::vector<AffixRow>* rows : {&prefixes_, &suffixes_})
        for (AffixRow& row : *rows) {
            row.family->clear();
            row.upgrade->setCurrentIndex(0);
        }
    loading_ = wasLoading;
    fillOrganLegendaries();
    refreshAffixChoices();
}

// Repopulates every affix row's choices: families of this side within the item level, not already used,
// and within the Advanced/Ultimate limits counting the other rows. Keeps each row's current choice.
void CraftDialog::refreshAffixChoices() {
    const bool wasLoading = loading_;
    loading_ = true;
    const nlohmann::json* t = typeData();
    const int ilvl = ilvl_->currentData().toInt();
    const std::string corrosion = ss(corrosion_->currentData().toString());

    for (auto [rows, key] : {std::pair{&prefixes_, "prefixes"}, std::pair{&suffixes_, "suffixes"}}) {
        // Families and their library, from the type's rows.
        std::map<long long, std::pair<std::string, std::string>> families;   // id -> (label, library)
        if (t) {
            for (const auto& r : (*t)[key]) {
                const long long id = r.value("family", 0LL);
                if (cardOnly_ && !cardFamilies_.contains(id)) continue;   // the lists' other choices are never seen
                if (r.value("level", 0) > ilvl || r.value("tier", "") == "0+") continue;
                if (!families.contains(id) || r.value("tier", "") == "1")
                    families[id] = {r.value("text", ""), r.value("library", "")};
            }
        }
        for (std::size_t i = 0; i < rows->size(); ++i) {
            AffixRow& row = (*rows)[i];
            const long long current = row.family->currentData().toLongLong();
            // Counts of the other rows (both sides).
            int advanced = 0, ultimate = 0;
            std::set<long long> used;
            for (std::vector<AffixRow>* all : {&prefixes_, &suffixes_})
                for (AffixRow& other : *all) {
                    if (&other == &row || other.family->currentIndex() <= 0) continue;
                    const long long id = other.family->currentData().toLongLong();
                    used.insert(id);
                    const std::string lib = ss(other.family->currentData(Qt::UserRole + 1).toString());
                    advanced += lib == "Advanced";
                    ultimate += lib == "Ultimate";
                }
            row.family->clear();
            row.family->addItem(tr("(Empty)"), 0LL);
            for (const auto& [id, info] : families) {
                const auto& [label, library] = info;
                if (used.contains(id) && id != current) continue;
                if (library == "Advanced" && advanced >= 2 && id != current) continue;
                if (library == "Ultimate" && ultimate >= 2 && id != current) continue;
                QString text = qs(label);
                text.remove(rangePattern());
                row.family->addItem(QString("[%1] %2").arg(qs(library), text.simplified()), id);
                row.family->setItemData(row.family->count() - 1, qs(library), Qt::UserRole + 1);
            }
            const int index = row.family->findData(current);
            row.family->setCurrentIndex(index < 0 ? 0 : index);
            refreshTiers(row);
        }
    }

    // Corrosion upgrades (owner). Crafted gear: Arrogance 1 affix, Desecration 2, by 1 tier. Vorax limbs:
    // Hyperplastic 1 random affix, Limb-Stitched 2, Metamorphosized every prefix, Derived every suffix, by
    // 1-2 tiers. The planner lets the user pick which affixes and by how much.
    struct Rule { int rows; int maxStep; bool prefixes; bool suffixes; };
    const Rule rule = corrosion == "arrogance"         ? Rule{1, 1, true, true}
                      : corrosion == "desecration"     ? Rule{2, 1, true, true}
                      : corrosion == "hyperplastic"    ? Rule{1, 2, true, true}
                      : corrosion == "stitched"        ? Rule{2, 2, true, true}
                      : corrosion == "metamorphosized" ? Rule{3, 2, true, false}
                      : corrosion == "derived"         ? Rule{3, 2, false, true}
                                                       : Rule{0, 0, false, false};
    int upgraded = 0;
    for (std::vector<AffixRow>* rows : {&prefixes_, &suffixes_})
        for (AffixRow& row : *rows) {
            const bool sideAllowed = rows == &prefixes_ ? rule.prefixes : rule.suffixes;
            const int step = row.upgrade->currentIndex();
            if (step > 0 && (!sideAllowed || upgraded >= rule.rows || step > rule.maxStep || row.family->currentIndex() <= 0))
                row.upgrade->setCurrentIndex(0);
            upgraded += row.upgrade->currentIndex() > 0;
        }
    for (std::vector<AffixRow>* rows : {&prefixes_, &suffixes_})
        for (AffixRow& row : *rows) {
            const bool sideAllowed = rows == &prefixes_ ? rule.prefixes : rule.suffixes;
            const int keep = row.upgrade->currentIndex();
            row.upgrade->clear();
            row.upgrade->addItem(tr("No upgrade"));
            for (int s = 1; s <= rule.maxStep; ++s) row.upgrade->addItem((s > 1 ? tr("Corrosion +%1 tiers") : tr("Corrosion +%1 tier")).arg(s));
            row.upgrade->setCurrentIndex(std::min(keep, row.upgrade->count() - 1));
            row.upgrade->setEnabled(row.family->currentIndex() > 0 && sideAllowed &&
                                    (keep > 0 || upgraded < rule.rows));
            updateRoll(row);
        }

    // A grafted legendary line picked by Hyperplastic or Limb-Stitched turns into its corroded version
    // (tier steps do nothing to it); it uses one of the outcome's random picks (owner).
    const bool organsCanCorrode = corrosion == "hyperplastic" || corrosion == "stitched";
    for (int i = 0; i < 2; ++i) {
        QCheckBox* box = organCorroded_[i];
        if (box->isChecked() && (!organsCanCorrode || upgraded >= rule.rows)) box->setChecked(false);
        upgraded += box->isChecked();
    }
    for (int i = 0; i < 2; ++i)
        organCorroded_[i]->setEnabled(organsCanCorrode && !organLegendary_->currentData().toString().isEmpty() &&
                                      (organCorroded_[i]->isChecked() || upgraded < rule.rows));
    loading_ = wasLoading;
    updateSummary();
}

void CraftDialog::refreshTiers(AffixRow& row) {
    const bool wasLoading = loading_;
    loading_ = true;
    const QString current = row.tier->currentData().toString();
    row.tier->clear();
    const nlohmann::json* t = typeData();
    const long long id = row.family->currentData().toLongLong();
    if (t && id != 0) {
        const char* key = std::any_of(prefixes_.begin(), prefixes_.end(), [&](const AffixRow& r) { return &r == &row; })
                              ? "prefixes" : "suffixes";
        std::vector<std::string> tiers;
        for (const auto& r : (*t)[key])
            if (r.value("family", 0LL) == id && r.value("tier", "") != "0+" && r.value("level", 0) <= ilvl_->currentData().toInt())
                tiers.push_back(r.value("tier", ""));
        std::sort(tiers.begin(), tiers.end(), [](const auto& a, const auto& b) { return tierRank(a) < tierRank(b); });
        for (const auto& tier : tiers) row.tier->addItem(tierName(tier), qs(tier));
    }
    const int index = row.tier->findData(current);
    row.tier->setCurrentIndex(index < 0 ? 0 : index);
    loading_ = wasLoading;
    updateRoll(row);
}

// Shows the chosen tier's text (1-2 tiers better when upgraded by corrosion) with its sliders.
void CraftDialog::updateRoll(AffixRow& row) {
    const nlohmann::json* t = typeData();
    const long long id = row.family->currentData().toLongLong();
    if (!t || id == 0 || row.tier->count() == 0) {
        row.roll->setText({});
        row.label->clear();
        updateSummary();
        return;
    }
    const char* key = std::any_of(prefixes_.begin(), prefixes_.end(), [&](const AffixRow& r) { return &r == &row; })
                          ? "prefixes" : "suffixes";
    std::vector<const nlohmann::json*> family;
    for (const auto& r : (*t)[key])
        if (r.value("family", 0LL) == id) family.push_back(&r);
    std::sort(family.begin(), family.end(),
              [](const auto* a, const auto* b) { return tierRank(a->value("tier", "")) < tierRank(b->value("tier", "")); });
    const std::string chosen = ss(row.tier->currentData().toString());
    auto it = std::find_if(family.begin(), family.end(), [&](const auto* r) { return r->value("tier", "") == chosen; });
    if (it == family.end()) return;
    for (int s = row.upgrade->currentIndex(); s > 0 && it != family.begin(); --s) --it;   // better tiers
    const nlohmann::json& r = **it;
    const QString text = qs(r.value("text", ""));
    if (text != row.roll->text()) row.roll->setText(text);
    row.label->setText(QString("<b>%1</b> %2").arg(tierName(r.value("tier", "")), shownText(qs(r.value("library", "")))));
    updateSummary();
}

// The Sequence's and the blend's rolls: on the board's detail pages for crafted gear and limbs, in the legendary's box
// otherwise.
void CraftDialog::placeExtraRolls() {
    const bool board = kind_->currentIndex() != 2;
    (board ? towerRollBoard_ : towerRollHome_)->addWidget(towerRoll_);
    (board ? blendRollBoard_ : blendRollHome_)->addWidget(blendingRoll_);
}

// The item's picture, name, and item level and slot, over both boards.
void CraftDialog::refreshHeader() {
    if (!itemName_) return;
    const int kind = kind_->currentIndex();
    if (kind == 2) itemInfo_->setText(tr("Legendary  |  %1").arg(lang::name(gearTypeName())));
    else itemInfo_->setText(tr("Item Level: %1  |  Slot: %2").arg(ilvl_->currentData().toInt()).arg(kind == 1 ? tr("Vorax limb") : lang::name(typeKey())));
    itemName_->setText(lang::name(itemKey()));
    refreshChangeBase();
    const QPixmap picture = gearImage(ss(itemKey()));
    itemPicture_->setPixmap(picture.isNull() ? QPixmap() : picture.scaled(72, 72, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    int affixes = 0;
    for (int s = 0; s < 6; ++s) affixes += rowAt(s).family->currentIndex() > 0;
    // Crafted gear by its affixes, as its card: 6 pink, 3-5 purple, 1-2 teal, none grey (owner, 2026-10-31).
    const QString colour = kind == 2 ? "#f2893b" : kind == 1 ? "#ff6a4c" : affixes >= 6 ? "#f0a4dc" : affixes >= 3 ? "#cdb6f4" : affixes >= 1 ? "#9fe4ee" : "#e2e2e2";
    itemName_->setStyleSheet(QString("color: %1;").arg(theme::readable(QColor(colour), theme::current().window).name()));
}

// The item as it stands, as its card in the Details view, beside the picture.
void CraftDialog::showPreview() {
    if (!cardMaker_) return;
    ItemCard card = cardMaker_(item());
    if (card.picture.isNull()) card.picture = gearImage(ss(itemKey()));
    previewPopup_->showCard(inLanguage(card), QRect(itemPicture_->mapToGlobal(QPoint(0, 0)), itemPicture_->size()));
}

bool CraftDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == itemPicture_) {
        if (event->type() == QEvent::Enter) showPreview();
        else if (event->type() == QEvent::Leave || event->type() == QEvent::Hide) previewPopup_->hide();
    }
    return QDialog::eventFilter(watched, event);
}

int CraftDialog::graftAt(int slot) const {
    if (kind_->currentIndex() != 1 || slot < 0 || slot > 5) return -1;
    const QString key = QString("%1:%2").arg(slot < 3 ? "prefix" : "suffix").arg(slot % 3);
    for (int i = 0; i < 2; ++i)
        if (!organRoll_[i]->text().isEmpty() && organSlot_[i]->currentData().toString() == key) return i;
    return -1;
}

// The Organ Grafts tab: the limb's graftable legendaries as a small inventory with a search and a tab for each gear slot (a player's
// request, 2026-12-30), then their lines.
void CraftDialog::buildOrganChooser(QVBoxLayout* pickColumn) {
    organChooser_ = new QWidget;
    auto* organColumn = new QVBoxLayout(organChooser_);
    organColumn->setContentsMargins(0, 0, 0, 0);
    organSearch_ = new QLineEdit;
    organSearch_->setPlaceholderText(tr("Search legendaries"));
    organSearch_->setClearButtonEnabled(true);
    organColumn->addWidget(organSearch_);
    organTabs_ = new QTabBar;
    organTabs_->setExpanding(true);
    organTabs_->setDrawBase(false);
    organColumn->addWidget(organTabs_);
    connect(organTabs_, &QTabBar::currentChanged, this, [this] {
        if (!tabsUpdating_) refreshOrganGrid();
    });
    organGrid_ = new TileGrid;
    auto* gridScroll = new QScrollArea;
    gridScroll->setWidgetResizable(true);
    gridScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    gridScroll->setWidget(organGrid_);
    gridScroll->setFixedHeight(276);
    organColumn->addWidget(gridScroll);
    pickColumn->addWidget(organChooser_);
    organNote_ = new QLabel;
    organNote_->setWordWrap(true);
    organNote_->setAlignment(Qt::AlignHCenter);
    pickColumn->addWidget(organNote_);
    connect(organSearch_, &QLineEdit::textChanged, this, [this] { refreshBoard(); });
}

constexpr int kOrganSlotRole = Qt::UserRole + 1;   // organLegendary_: the gear slot of each legendary

// Grafts `line` of `legendary` onto the affix slot, in place of its affix or graft.
void CraftDialog::graftLine(int slot, const QString& legendary, const QString& line) {
    int g = graftAt(slot);
    for (int i = 0; g < 0 && i < 2; ++i)
        if (organRoll_[i]->text().isEmpty()) g = i;
    if (g < 0) return;
    if (organLegendary_->currentData().toString() != legendary) {
        const int index = organLegendary_->findData(legendary);
        if (index < 0) return;
        organLegendary_->setCurrentIndex(index);   // refills the line lists: nothing else is grafted (see refreshBoard)
    }
    if (rowAt(slot).family->currentIndex() > 0) setAffix(slot, 0);
    organSlot_[g]->setCurrentIndex(organSlot_[g]->findData(QString("%1:%2").arg(slot < 3 ? "prefix" : "suffix").arg(slot % 3)));
    boardSlot_ = slot;
    pendingTab_ = 3;
    organLine_[g]->setCurrentIndex(std::max(0, organLine_[g]->findData(line)));   // refreshes the board
}

// The Organ Grafts tab's small inventory: the limb's graftable legendaries matching the search, with their pictures.
void CraftDialog::refreshOrganGrid() {
    const QString search = organSearch_->text().trimmed();
    // The slots whose legendaries match; the search leaves a tab with none for the first that has some.
    std::map<QString, int> matches;
    std::vector<int> found;
    for (int i = 1; i < organLegendary_->count(); ++i) {
        const QString name = organLegendary_->itemData(i).toString();
        if (!search.isEmpty() && !name.contains(search, Qt::CaseInsensitive) && !lang::name(name).contains(search, Qt::CaseInsensitive)) continue;
        found.push_back(i);
        ++matches[organLegendary_->itemData(i, kOrganSlotRole).toString()];
    }
    const auto slotOf = [this](int tab) { return organTabs_->tabData(tab).toString(); };
    tabsUpdating_ = true;
    for (int tab = 0; tab < organTabs_->count() && !found.empty() && !matches.contains(slotOf(organTabs_->currentIndex())); ++tab)
        if (matches.contains(slotOf(tab))) organTabs_->setCurrentIndex(tab);
    tabsUpdating_ = false;
    const QString shown = slotOf(organTabs_->currentIndex());
    const QString key = search + "|" + organChoice_ + "|" + shown + "|" + QString::number(organLegendary_->count());
    if (key == organGridKey_) return;
    organGridKey_ = key;
    std::vector<ItemTile*> tiles;
    for (const int i : found) {
        if (organLegendary_->itemData(i, kOrganSlotRole).toString() != shown) continue;
        const QString name = organLegendary_->itemData(i).toString();
        auto* tile = new ItemTile;
        tile->setItem(i, "legendary", gearImage(ss(name)), lang::name(name));
        tile->setDraggable(false);
        tile->setToolTip(lang::name(name));
        tile->setSelected(name == organChoice_);
        // After the click is done: choosing rebuilds these tiles.
        connect(tile, &ItemTile::clicked, this, [this, name] { QTimer::singleShot(0, this, [this, name] { chooseOrgan(name); }); });
        tiles.push_back(tile);
    }
    organGrid_->setTiles(tiles);
}

QStringList CraftDialog::organNames() const {
    QStringList out;
    if (!organChooser_->isVisibleTo(this)) return out;   // a legendary is grafted on another slot: no choice
    for (const ItemTile* tile : organGrid_->tiles())
        if (tile->isVisibleTo(organGrid_)) out << tile->toolTip();
    return out;
}

void CraftDialog::chooseOrgan(const QString& legendary) {
    organChoice_ = legendary;
    refreshBoard();
}

void CraftDialog::searchOrgans(const QString& text) { organSearch_->setText(text); }

QStringList CraftDialog::organTabNames() const {
    QStringList out;
    for (int i = 0; i < organTabs_->count(); ++i) out << organTabs_->tabData(i).toString();
    return out;
}

void CraftDialog::showOrganTab(int index) { organTabs_->setCurrentIndex(index); }

// A tab for each slot whose legendaries the limb grafts, opened on the limb's own.
void CraftDialog::fillOrganTabs(const QStringList& slotNames) {
    static const std::map<QString, QString> kOwn = {{"Head", "Helmet"}, {"Chest", "Chest Armor"}, {"Hands", "Gloves"}, {"Legs", "Boots"},
                                                    {"Neck", "Necklace"}, {"Digits", "Ring"}, {"Waist", "Belt"}};
    const bool wasUpdating = tabsUpdating_;
    tabsUpdating_ = true;
    while (organTabs_->count() > 0) organTabs_->removeTab(0);
    const nlohmann::json* t = typeData();
    const auto own = kOwn.find(t ? qs(t->value("name", "")).section(' ', -1) : QString());
    for (const QString& slot : slotNames) {
        const QString english = slot == "Chest Armor" ? QString("Chest") : slot;
        const int tab = organTabs_->addTab(QCoreApplication::translate("NewItemWizard", english.toUtf8().constData()));
        organTabs_->setTabData(tab, slot);
        if (own != kOwn.end() && own->second == slot) organTabs_->setCurrentIndex(tab);
    }
    organTabs_->updateGeometry();
    tabsUpdating_ = wasUpdating;
    organGridKey_.clear();
}

// Older items (and the game log) place a graft by its position among the side's lines; on the board a graft owns its
// slot. Where a graft's slot holds an affix, that side's affixes move, in order, to the slots the grafts leave free.
void CraftDialog::reflowGrafts() {
    if (kind_->currentIndex() != 1) return;
    for (int side = 0; side < 2; ++side) {
        bool clash = false;
        int lines = 0;
        for (int at = 0; at < 3; ++at) {
            clash |= graftAt(side * 3 + at) >= 0 && rowAt(side * 3 + at).family->currentIndex() > 0;
            lines += (graftAt(side * 3 + at) >= 0) + (rowAt(side * 3 + at).family->currentIndex() > 0);
        }
        if (!clash || lines > 3) continue;   // more than 3 lines cannot sit on the board: left as they are
        struct State { long long family; QString tier; int upgrade; std::vector<double> values; };
        std::vector<State> states;
        for (int at = 0; at < 3; ++at) {
            AffixRow& row = rowAt(side * 3 + at);
            if (row.family->currentIndex() <= 0) continue;
            states.push_back({row.family->currentData().toLongLong(), row.tier->currentData().toString(), row.upgrade->currentIndex(),
                              row.roll->values()});
            loading_ = true;
            row.family->setCurrentIndex(0);
            row.upgrade->setCurrentIndex(0);
            loading_ = false;
        }
        refreshAffixChoices();
        std::size_t next = 0;
        for (int at = 0; at < 3 && next < states.size(); ++at) {
            if (graftAt(side * 3 + at) >= 0) continue;
            AffixRow& row = rowAt(side * 3 + at);
            const State& state = states[next++];
            loading_ = true;
            row.family->setCurrentIndex(std::max(0, row.family->findData(state.family)));
            loading_ = false;
            refreshTiers(row);
            loading_ = true;
            row.tier->setCurrentIndex(std::max(0, row.tier->findData(state.tier)));
            row.upgrade->setCurrentIndex(std::min(state.upgrade, row.upgrade->count() - 1));
            loading_ = false;
            updateRoll(row);
            row.roll->setText(row.roll->text(), state.values);
        }
        refreshAffixChoices();
    }
}

// One slot per legendary line, in the order the editors sit (the game's order); each shows its editor alone.
void CraftDialog::buildLegendaryBoard() {
    for (BoardSlot* b : legendaryButtons_) {
        b->hide();
        b->deleteLater();
    }
    legendaryButtons_.clear();
    legendaryHolders_.clear();
    // Hidden at once: deleteLater waits for the event loop the call was made in, so a board rebuilt before the
    // Crafter's own exec() (a legendary switched while it opens) kept the old "Legendary affix" heading on screen,
    // at its old place over the lines, for as long as the dialog stayed open.
    while (QLayoutItem* item = legendarySlotsLayout_->takeAt(0)) {
        if (QWidget* w = item->widget(); w && !qobject_cast<BoardSlot*>(w)) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    auto* head = new QLabel(tr("Legendary affix"));
    QFont f = head->font();
    f.setPointSizeF(f.pointSizeF() * 1.1);
    head->setFont(f);
    int firstLine = -1;
    for (int i = 0; i < legendaryLines_->count(); ++i) {
        QWidget* holder = legendaryLines_->itemAt(i)->widget();
        if (!holder) continue;
        const bool implicit = std::find(legendaryImplicit_.begin(), legendaryImplicit_.end(), holder) != legendaryImplicit_.end();
        if (!implicit && firstLine < 0) {
            firstLine = static_cast<int>(legendaryHolders_.size());
            legendarySlotsLayout_->addWidget(head);
        }
        auto* tile = new BoardSlot;
        const int index = static_cast<int>(legendaryHolders_.size());
        connect(tile, &BoardSlot::clicked, this, [this, index] { selectLegendaryLine(index); });
        legendarySlotsLayout_->addWidget(tile);
        legendaryButtons_.push_back(tile);
        legendaryHolders_.push_back(holder);
    }
    if (firstLine < 0) {
        head->deleteLater();
        firstLine = 0;
    }
    legendarySlotsLayout_->addStretch();
    legendarySel_ = -1;
    selectLegendaryLine(firstLine);
}

void CraftDialog::selectLegendaryLine(int index) {
    if (legendaryHolders_.empty()) return;
    legendarySel_ = std::clamp(index, 0, static_cast<int>(legendaryHolders_.size()) - 1);
    refreshLegendaryBoard();
}

QStringList CraftDialog::legendaryBoardLines() const {
    QStringList out;
    for (const BoardSlot* b : legendaryButtons_) out << b->text();
    return out;
}

void CraftDialog::refreshLegendaryBoard() {
    if (legendaryHolders_.empty() || legendarySel_ < 0) return;
    const bool implicitDropped = aemberDropsImplicit();
    for (std::size_t i = 0; i < legendaryHolders_.size(); ++i) {
        QWidget* holder = legendaryHolders_[i];
        BoardSlot* tile = legendaryButtons_[i];
        QString text;
        QString tier;   // empty: a plain line
        int tierNumber = 1;
        bool corroded = false;
        if (auto it = std::find(legendaryImplicit_.begin(), legendaryImplicit_.end(), holder); it != legendaryImplicit_.end()) {
            text = (*it)->resolved();
            tile->setVisible(!implicitDropped);   // a First Aember Mutation drops it (see resolvedLines)
        } else {
            for (std::size_t k = 0; k < legendaryRolls_.size(); ++k)
                if (legendaryRolls_[k]->parentWidget() == holder) {
                    text = legendaryRolls_[k]->resolved();
                    corroded = legendaryCorroded_[k]->isChecked();
                    tierNumber = corroded ? 0 : legendaryTier(k);
                    tier = QString("T%1").arg(tierNumber);
                }
            for (const ChoiceRow& c : legendaryChoices_)
                if (c.roll->parentWidget() == holder) {
                    text = c.roll->resolved();
                    corroded = c.corroded->isChecked();
                    tierNumber = corroded ? 0 : 1;
                    tier = QString("T%1").arg(tierNumber);
                }
        }
        text.replace(" | ", "\n");
        tile->setContent(text, tier, tier.isEmpty() ? QColor() : tierColor(tierNumber), {}, false,
                         corroded ? QColor("#a68cf0") : QColor());
        tile->setShown(shownText(text));
        tile->setSelected(static_cast<int>(i) == legendarySel_);
        holder->setVisible(static_cast<int>(i) == legendarySel_);
    }
    legendaryDetailHint_->setText(legendaryHolders_.size() > 1 ? tr("The chosen affix: its rolls and corrosion") : QString());
}

CraftDialog::AffixRow& CraftDialog::rowAt(int slot) { return slot < 3 ? prefixes_[slot] : suffixes_[slot - 3]; }
const CraftDialog::AffixRow& CraftDialog::rowAt(int slot) const { return slot < 3 ? prefixes_[slot] : suffixes_[slot - 3]; }

// The slot's possible affixes: every family of its side, greyed with the game's reason when it cannot be added. With
// no tier, as the game's list: each range over the tiers the item level can craft (T1 at most; T0 is a tier option, not
// a crafted roll) and its highest tier. With a tier ("3"), each at that tier, or greyed when it has none.
std::vector<CraftDialog::Possible> CraftDialog::possibleAffixes(int slot, const std::string& tier) const {
    std::vector<Possible> out;
    const nlohmann::json* t = typeData();
    if (!t || slot < 0 || slot > 5) return out;
    const char* key = slot < 3 ? "prefixes" : "suffixes";
    const int ilvl = ilvl_->currentData().toInt();
    const AffixRow& self = rowAt(slot);
    std::set<long long> used;
    int advanced = 0, ultimate = 0;
    for (int s = 0; s < 6; ++s) {
        const AffixRow& other = rowAt(s);
        if (s == slot || other.family->currentIndex() <= 0) continue;
        used.insert(other.family->currentData().toLongLong());
        const QString lib = other.family->currentData(Qt::UserRole + 1).toString();
        advanced += lib == "Advanced";
        ultimate += lib == "Ultimate";
    }
    std::vector<long long> order;
    std::map<long long, std::vector<const nlohmann::json*>> families;
    for (const auto& r : (*t)[key]) {
        const long long id = r.value("family", 0LL);
        if (!families.contains(id)) order.push_back(id);
        families[id].push_back(&r);
    }
    for (const long long id : order) {
        std::vector<const nlohmann::json*> craftable, all;
        bool missing = false;   // the chosen tier is not one of this affix's
        auto collect = [&](bool exact) {
            for (const auto* r : families[id]) {
                const std::string rt = r->value("tier", "");
                if (exact ? rt != tier : tierRank(rt) < 1) continue;
                if (!r->value("crafted", true)) continue;   // affix_tiers.json's tiers past T7: not on the board
                all.push_back(r);
                if (r->value("level", 0) <= ilvl) craftable.push_back(r);
            }
        };
        collect(!tier.empty());
        if (all.empty() && !tier.empty()) {
            missing = true;
            collect(false);
        }
        if (all.empty()) continue;
        const auto& tiers = craftable.empty() ? all : craftable;
        const auto* best = *std::min_element(tiers.begin(), tiers.end(), [](const auto* a, const auto* b) {
            return tierRank(a->value("tier", "")) < tierRank(b->value("tier", ""));
        });
        // The ranges from the lowest tier's low to the best tier's high: "+(28-180) Max Mana".
        const QString text = qs(best->value("text", ""));
        std::vector<std::pair<double, double>> span;
        for (const auto* r : tiers) {
            auto it = rangePattern().globalMatch(qs(r->value("text", "")));
            for (std::size_t i = 0; it.hasNext(); ++i) {
                const auto m = it.next();
                double lo = m.captured(1).toDouble(), hi = m.captured(2).toDouble();
                if (lo > hi) std::swap(lo, hi);
                if (i >= span.size()) span.push_back({lo, hi});
                else span[i] = {std::min(span[i].first, lo), std::max(span[i].second, hi)};
            }
        }
        QString shown;
        qsizetype last = 0;
        auto it = rangePattern().globalMatch(text);
        for (std::size_t i = 0; it.hasNext(); ++i) {
            const auto m = it.next();
            shown += text.mid(last, m.capturedStart() - last);
            shown += QString("(%1-%2)").arg(QString::number(span[i].first), QString::number(span[i].second));
            last = m.capturedEnd();
        }
        shown += text.mid(last);
        Possible p{id, shown.replace(" | ", "\n"), qs(best->value("library", "")), tierName(best->value("tier", "")), true, {}, {}};
        const int minLevel = (*std::min_element(all.begin(), all.end(), [](const auto* a, const auto* b) {
                                 return a->value("level", 0) < b->value("level", 0);
                             }))->value("level", 0);
        const auto because = [&p](const char* why, const QString& what = {}) {
            p.why = what.isEmpty() ? QString(why) : QString(why).arg(what);
            p.whyShown = what.isEmpty() ? tr(why) : tr(why).arg(shownText(what));
        };
        if (missing) because(QT_TR_NOOP("No T%1 for this affix"), qs(tier));
        else if (craftable.empty()) because(QT_TR_NOOP("Unlocks at Item Lv. %1"), QString::number(minLevel));
        else if (used.contains(id)) because(QT_TR_NOOP("The same type of affix already exists"));
        else if (id != self.family->currentData().toLongLong() &&
                 ((p.library == "Advanced" && advanced >= 2) || (p.library == "Ultimate" && ultimate >= 2)))
            because(QT_TR_NOOP("A gear can have up to 2 %1 affix(es)"), p.library);
        p.enabled = p.why.isEmpty();
        out.push_back(p);
    }
    return out;
}

// The tiers the slot's side has at this item level, worst first ("7" ... "1", then "0" on Priceless gear).
std::vector<std::string> CraftDialog::boardTiers(int slot) const {
    std::set<int> ranks;
    if (const nlohmann::json* t = typeData())
        for (const auto& r : (*t)[slot < 3 ? "prefixes" : "suffixes"])
            if (const int rank = tierRank(r.value("tier", ""));
                rank >= 0 && r.value("level", 0) <= ilvl_->currentData().toInt() && r.value("crafted", true))
                ranks.insert(rank);
    std::vector<std::string> out;
    for (auto it = ranks.rbegin(); it != ranks.rend(); ++it) out.push_back(std::to_string(*it));
    return out;
}

void CraftDialog::selectSlot(int slot) {
    boardSlot_ = std::clamp(slot, 0, 9);
    if (boardSlot_ < 6) {
        const AffixRow& row = rowAt(boardSlot_);
        // The tab of the slot's affix, so it shows highlighted, and its tier; an empty slot starts at the best tier
        // the item can craft (T1, or T2 below item level 86).
        const QString lib = row.family->currentData(Qt::UserRole + 1).toString();
        pendingTab_ = lib == "Advanced" ? 1 : lib == "Ultimate" ? 2 : lib == "Basic" ? 0 : -1;
        if (graftAt(boardSlot_) >= 0) pendingTab_ = 3;   // Organ Grafts
        if (row.family->currentIndex() > 0) {
            tierChoice_ = ss(row.tier->currentData().toString());
        } else {
            const auto tiers = boardTiers(boardSlot_);
            tierChoice_.clear();
            for (const std::string& t : tiers)
                if (tierRank(t) >= 1) tierChoice_ = t;   // the last one: the best craftable
        }
    } else {
        pendingTab_ = -1;
    }
    boardMode_ = -1;   // the tabs are rebuilt for the slot's kind
    refreshBoard();
}

bool CraftDialog::setAffix(int slot, long long family, const std::string& tier) {
    if (slot < 0 || slot > 5) return false;
    AffixRow& row = rowAt(slot);
    const int index = family == 0 ? 0 : row.family->findData(family);
    if (index < 0) return false;
    if (const int g = graftAt(slot); g >= 0 && family != 0) organLine_[g]->setCurrentIndex(0);   // the affix replaces it
    boardSlot_ = slot;
    row.family->setCurrentIndex(index);   // refreshes tiers and the other rows' choices
    // The tier asked for, else the best the item can craft (T1 at most: T0 is picked in "Tier:").
    int chosen = tier.empty() ? -1 : row.tier->findData(qs(tier));
    for (int i = 0; chosen < 0 && i < row.tier->count(); ++i)
        if (tierRank(ss(row.tier->itemData(i).toString())) >= 1) chosen = i;
    if (chosen >= 0) row.tier->setCurrentIndex(chosen);
    updateRoll(row);
    refreshBoard();
    return true;
}

QString CraftDialog::slotText(int slot) const {
    if (slot == 6) return towerRoll_->text().isEmpty() ? QString("Empty affix") : towerRoll_->resolved().replace(" | ", "\n");
    if (slot == 7) {
        if (blendingRoll_->text().isEmpty()) return "Empty affix";
        // A ritual named after a talent shows its name, as the game's card does.
        static const QRegularExpression named(QStringLiteral("^\\[([^\\]]+)\\]"));
        const QString text = blendingRoll_->resolved();
        const auto m = named.match(text);
        return m.hasMatch() ? m.captured(1) : text;
    }
    if (slot >= 8) {
        const std::size_t i = slot - 8;
        return i < baseAffixes_.size() ? baseAffixes_[i]->resolved().replace(" | ", "\n") : QString("Empty affix");
    }
    if (const int g = graftAt(slot); g >= 0)
        return organLegendary_->currentData().toString() + ": " + organRoll_[g]->resolved().replace(" | ", "\n");
    const AffixRow& row = rowAt(slot);
    return row.family->currentIndex() > 0 ? row.roll->resolved().replace(" | ", "\n") : QString("Empty affix");
}

QString CraftDialog::slotShown(int slot) const {
    if (const int g = graftAt(slot); g >= 0)
        return lang::name(organLegendary_->currentData().toString()) + ": " + shownText(organRoll_[g]->resolved().replace(" | ", "\n"));
    return shownText(slotText(slot));
}

QStringList CraftDialog::pickerLines() const {
    QStringList out;
    for (int i = 0; i < pickLayout_->count(); ++i)
        if (auto* row = qobject_cast<PickRow*>(pickLayout_->itemAt(i)->widget()); row && row->isVisibleTo(this))
            out << row->text();
    return out;
}

void CraftDialog::pickLine(const QString& start) {
    for (int i = 0; i < pickLayout_->count(); ++i)
        if (auto* row = qobject_cast<PickRow*>(pickLayout_->itemAt(i)->widget()); row && row->text().startsWith(start)) {
            emit row->clicked();
            QCoreApplication::processEvents();   // the pick is applied once the click is done
            return;
        }
}

void CraftDialog::setPickerTab(int index) { libraryTabs_->setCurrentIndex(index); }

void CraftDialog::refreshBoard() {
    if (cardOnly_ || !libraryTabs_ || !tower_ || !blending_ || kind_->currentIndex() == 2) return;
    const bool sequence = tower_->count() > 1, blend = blending_->count() > 1;
    const int maxBase = maxBaseAffixes();
    if ((boardSlot_ == 6 && !sequence) || (boardSlot_ == 7 && !blend) || (boardSlot_ >= 8 && boardSlot_ - 8 >= maxBase)) boardSlot_ = 0;
    // An empty base slot past the first empty one fills that one.
    const int baseSlot = std::min<int>(boardSlot_ - 8, static_cast<int>(baseAffixes_.size()));

    // The slots.
    int filled[2] = {0, 0};
    for (int s = 0; s < 6; ++s) {
        // A graft shows on the slot it rolled on, with its legendary's name and a T1 box (T0 when corroded).
        if (const int g = graftAt(s); g >= 0) {
            ++filled[s / 3];
            const bool corroded = organCorroded_[g]->isChecked();
            slotButtons_[s]->setContent(slotText(s), corroded ? "T0" : "T1", tierColor(corroded ? 0 : 1), {}, false,
                                        corroded ? QColor("#a68cf0") : QColor());
            continue;
        }
        const AffixRow& row = rowAt(s);
        const bool set = row.family->currentIndex() > 0;
        filled[s / 3] += set;
        const int tier = tierRank(ss(row.tier->currentData().toString())) - row.upgrade->currentIndex();
        slotButtons_[s]->setContent(slotText(s), set ? (tier < 0 ? QString("T0+") : QString("T%1").arg(tier)) : QString(),
                                    tierColor(tier), {}, !set, row.upgrade->currentIndex() > 0 ? QColor("#a68cf0") : QColor());
    }
    for (int i = 0; i < 2; ++i) {
        const bool set = i < static_cast<int>(baseAffixes_.size());
        bool corroded = false;
        const int tier = set ? baseAffixTier(baseAffixes_[i]->text(), &corroded) : 0;
        slotButtons_[8 + i]->setContent(slotText(8 + i), set ? QString("T%1").arg(tier) : QString(), tierColor(tier), {}, !set,
                                        corroded ? QColor("#a68cf0") : QColor());
        slotButtons_[8 + i]->setVisible(i < maxBase);
    }
    baseHead_->setText(tr("Base Affix (%1/%2)").arg(std::min(static_cast<int>(baseAffixes_.size()), maxBase)).arg(maxBase));
    baseHead_->setVisible(maxBase > 0);
    const bool hasSequence = !towerRoll_->text().isEmpty(), hasBlend = !blendingRoll_->text().isEmpty();
    // A Sequence in T1's colour, an Advanced one in T0's (owner, 2026-10-31), with its ring as on the item's card.
    const QColor sequenceColour = tierColor(advancedSequence() ? 0 : 1);
    QPixmap ring(44, 44);
    ring.fill(Qt::transparent);
    {
        QPainter p(&ring);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(sequenceColour, 4));
        p.drawEllipse(QRectF(8, 8, 28, 28));
    }
    slotButtons_[6]->setContent(slotText(6), {}, sequenceColour, hasSequence ? ring : QPixmap(), !hasSequence);
    const bool ultimateBlend = hasBlend && isUltimateRitual(ss(slotText(7)));
    // Medium and core talents in T1's colour, an aromatic one in T0's (owner, 2026-10-31).
    slotButtons_[7]->setContent(slotText(7), {}, tierColor(ultimateBlend ? 0 : 1),
                                hasBlend ? blendingPot(ultimateBlend, 22) : QPixmap(), !hasBlend);
    sequenceHead_->setText(tr("Sequence (%1/1)").arg(hasSequence ? 1 : 0));
    blendHead_->setText(tr("Blending Affix (%1/1)").arg(hasBlend ? 1 : 0));
    for (QWidget* w : {static_cast<QWidget*>(sequenceHead_), static_cast<QWidget*>(slotButtons_[6])}) w->setVisible(sequence);
    for (QWidget* w : {static_cast<QWidget*>(blendHead_), static_cast<QWidget*>(slotButtons_[7])}) w->setVisible(blend);
    sideHead_[0]->setText(tr("Pre-fix (%1/3)").arg(filled[0]));
    sideHead_[1]->setText(tr("Suffix (%1/3)").arg(filled[1]));
    for (int s = 0; s < 10; ++s) {
        slotButtons_[s]->setShown(slotShown(s));
        slotButtons_[s]->setSelected(s == boardSlot_);
    }

    // The picker's tabs for the slot's kind: affixes, Sequences, blends or base affixes.
    const bool mutation = corrosion_->currentData().toString() == "mutation";
    const int mode = boardSlot_ < 6 ? 0 : boardSlot_ == 6 ? 1 : boardSlot_ == 7 ? 2 : 3;
    const bool vorax = kind_->currentIndex() == 1;
    const int tabsKey = mode == 0 && vorax ? 4 : mode;   // a Vorax limb's affix slots have an Organ Grafts tab
    if (tabsKey != boardMode_) {
        boardMode_ = tabsKey;
        tabsUpdating_ = true;
        while (libraryTabs_->count() > 0) libraryTabs_->removeTab(0);
        const QStringList tabs = mode == 0   ? QStringList{tr("Basic Affix"), tr("Advanced Affix"), tr("Ultimate Affix")}
                                 : mode == 1 ? QStringList{tr("Intermediate Sequence"), tr("Advanced Sequence")}
                                 : mode == 2 ? QStringList{tr("Medium Talent"), tr("Core Talent"), tr("Aromatic Talent")}
                                             : QStringList{mutation ? tr("Corrosion Base Affix") : tr("Base Affix")};
        for (const QString& tab : tabs) libraryTabs_->addTab(tab);
        if (tabsKey == 4) libraryTabs_->addTab(tr("Organ Grafts"));
        // Tabs added before the window is shown do not tell the layout: the bar opened with no height.
        libraryTabs_->updateGeometry();
        // The tab of what the slot holds.
        int tab = mode == 0 ? std::max(0, pendingTab_) : 0;
        if (mode == 1 && advancedSequence()) tab = 1;
        if (mode == 2 && hasBlend) {
            const QString text = blending_->currentData().toString();
            tab = !text.startsWith('[') ? 0 : isUltimateRitual(ss(slotText(7))) ? 2 : 1;
        }
        libraryTabs_->setCurrentIndex(tab);
        tabsUpdating_ = false;
    } else if (mode == 0 && pendingTab_ >= 0) {
        tabsUpdating_ = true;
        libraryTabs_->setCurrentIndex(pendingTab_);
        tabsUpdating_ = false;
    }
    pendingTab_ = -1;
    if (mode == 3) libraryTabs_->setTabText(0, mutation ? tr("Corrosion Base Affix") : tr("Base Affix"));
    const int tab = libraryTabs_->currentIndex();

    // The picker's rows: hidden now, deleted later (one may be the row whose click led here).
    while (pickLayout_->count() > 1) {
        QLayoutItem* item = pickLayout_->takeAt(0);
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    picks_.clear();
    // mod: what picking it puts on the item, for its DPS.
    auto addRow = [this](const QString& text, const QString& shown, const QString& tier, const QColor& colour, bool enabled, const QString& why,
                         bool selected, ModPick mod, std::function<void()> pick) {
        auto* row = new PickRow;
        row->setContent(text, tier, colour, enabled, why);
        row->setShown(shown, why);
        row->setSelected(selected);
        // After the click is done: picking rebuilds these rows.
        connect(row, &PickRow::clicked, this, [this, pick] { QTimer::singleShot(0, this, pick); });
        pickLayout_->insertWidget(pickLayout_->count() - 1, row);
        mod.row = row;
        mod.same = selected;
        if (enabled && modDps_) row->setDps(modDps_->last(QString("pick %1 %2").arg(boardSlot_).arg(text)));
        if (enabled) picks_.push_back(std::move(mod));
    };
    const ModPlace there = placeOf(boardSlot_ >= 8 ? 8 + baseSlot : boardSlot_);
    QString warning;
    const int graft = boardSlot_ < 6 ? graftAt(boardSlot_) : -1;
    const bool organs = mode == 0 && vorax && tab == 3;
    const bool slotFilled = boardSlot_ < 6    ? rowAt(boardSlot_).family->currentIndex() > 0 || graft >= 0
                            : boardSlot_ == 6 ? hasSequence
                            : boardSlot_ == 7 ? hasBlend
                                              : baseSlot < static_cast<int>(baseAffixes_.size());
    boardHint_->setText(slotFilled ? tr("Replace the affix at this location") : tr("Add an affix at this location"));
    tierBar_->setVisible(mode == 0 && !organs);
    organChooser_->setVisible(false);
    organNote_->setVisible(organs);
    if (organs) {
        // Organ Grafts (owner, 2026-10-31): a limb grafts up to 2 lines of one legendary. With none grafted elsewhere,
        // the graftable legendaries as a small inventory (searchable); once one is grafted, only its lines.
        int used = 0;
        for (int i = 0; i < 2; ++i) used += !organRoll_[i]->text().isEmpty();
        const bool locked = used - (graft >= 0 ? 1 : 0) > 0;
        if (graft >= 0 || locked) organChoice_ = organLegendary_->currentData().toString();
        organChooser_->setVisible(!locked);
        if (const int at = organLegendary_->findData(organChoice_); !locked && at > 0 && organChoice_ != organTabFor_)   // its own slot's tab
            for (int i = 0; i < organTabs_->count(); ++i)
                if (organTabs_->tabData(i) == organLegendary_->itemData(at, kOrganSlotRole)) organTabs_->setCurrentIndex(i);
        organTabFor_ = organChoice_;
        if (!locked) refreshOrganGrid();
        const QString legendary = organChoice_;
        organNote_->setText(locked ? tr("Grafted from %1: %2 of 2 graft affixes used").arg(lang::name(legendary)).arg(used)
                            : legendary.isEmpty() ? tr("Choose a legendary to graft its affixes")
                                                  : tr("%1: choose an affix to graft here").arg(lang::name(legendary)));
        if (const nlohmann::json* l = legendaryData(ss(legendary)))
            for (const auto& entry : graftableLines(*l)) {   // with the lines it rolls one of
                const QString text = qs(entry.value("text", ""));
                bool elsewhere = false;
                for (int i = 0; i < 2; ++i)
                    elsewhere |= i != graft && !organRoll_[i]->text().isEmpty() && organLine_[i]->currentData().toString() == text;
                const QString why = elsewhere                ? tr("Already grafted")
                                    : graft < 0 && used >= 2 ? tr("A limb grafts up to 2 affixes")
                                                             : QString();
                const bool selected = graft >= 0 && organLine_[graft]->currentData().toString() == text;
                const int slot = boardSlot_;
                const QString lines = QString(text).replace(" | ", "\n");
                addRow(lines, shownText(lines), "T1", tierColor(1), why.isEmpty(), why, selected,
                       graftPick(slot, legendary, entry), [this, slot, legendary, text] { graftLine(slot, legendary, text); });
            }
    } else if (mode == 0) {
        tierBar_->setTiers(boardTiers(boardSlot_), tierChoice_);
        const QString library = tab == 1 ? "Advanced" : tab == 2 ? "Ultimate" : "Basic";
        const long long current = rowAt(boardSlot_).family->currentData().toLongLong();
        for (const Possible& p : possibleAffixes(boardSlot_, tierChoice_)) {
            if (p.library != library) continue;
            const bool limit = p.why.startsWith("A gear");
            if (limit) warning = p.whyShown;
            const int rank = p.highest.mid(1).toInt();
            const long long family = p.family;
            const std::string tier = tierChoice_;
            addRow(p.text, shownText(p.text), p.highest, tierColor(rank), p.enabled, limit ? QString() : p.whyShown, p.family == current,
                   affixPick(boardSlot_, family, tier), [this, family, tier] { setAffix(boardSlot_, family, tier); });
        }
        if (library == "Ultimate" && ilvl_->currentData().toInt() < 100) warning = tr("Unable to add Ultimate Affixes to non-Priceless gear.");
    } else if (mode == 1) {
        // The weapon type's Sequences (the list holds only those), Intermediate or Advanced.
        const QString kind = tab == 1 ? "Advanced" : "Intermediate";
        for (int i = 1; i < tower_->count(); ++i) {
            const QString its = tower_->itemData(i, kSequenceRole).toString();
            if (!its.startsWith(kind)) continue;
            const QString text = tower_->itemData(i).toString();
            const QString lines = QString(text).replace(" | ", "\n");
            addRow(lines + "\n" + its, shownText(lines) + "\n" + shownSequence(its), {}, {}, true, {},
                   i == tower_->currentIndex(), ModPick{nullptr, there, "tower", text}, [this, i] { tower_->setCurrentIndex(i); });
        }
    } else if (mode == 3) {
        // The type's base affixes, or after a Mutation its Corrosion Base ones, each with tlidb's tier.
        if (const nlohmann::json* t = typeData()) {
            const QString current = baseSlot < static_cast<int>(baseAffixes_.size()) ? baseAffixes_[baseSlot]->text() : QString();
            for (const auto& a : t->value(mutation ? "corrosion_base" : "base_affixes", nlohmann::json::array())) {
                const QString text = qs(a.get<std::string>());
                const int tier = baseAffixTier(text);
                const QString lines = QString(text).replace(" | ", "\n");
                addRow(lines, shownText(lines), QString("T%1").arg(tier), tierColor(tier), true, {}, text == current,
                       ModPick{nullptr, there, "base_affix", text}, [this, text, baseSlot] {
                           if (baseSlot < static_cast<int>(baseAffixes_.size())) {
                               baseAffixes_[baseSlot]->setText(text);
                               updateSummary();
                           } else {
                               boardSlot_ = 8 + static_cast<int>(baseAffixes_.size());
                               addBaseAffix(text, RollEditor::defaults(text));
                           }
                       });
            }
        }
    } else {
        // Blends: a plain line is a medium talent; "[Name] ..." a core talent, an aromatic one for the Ultimate rituals.
        static const QRegularExpression named(QStringLiteral("^\\[([^\\]]+)\\]\\s*"));
        for (int i = 1; i < blending_->count(); ++i) {
            const QString text = blending_->itemData(i).toString();
            const auto m = named.match(text);
            const int group = !m.hasMatch() ? 0 : isUltimateRitual(ss(m.captured(1))) ? 2 : 1;
            if (group != tab) continue;
            const QString shown = m.hasMatch() ? m.captured(1) + "\n" + text.mid(m.capturedEnd()).replace(" | ", "\n") : text;
            addRow(shown, lang::english() ? shown : shownRitual(text), {}, {}, true, {}, i == blending_->currentIndex(), ModPick{nullptr, there, "blending", text},
                   [this, i] { blending_->setCurrentIndex(i); });
        }
    }
    boardWarning_->setText(warning);
    boardWarning_->setVisible(!warning.isEmpty());

    // The chosen line's corrosion upgrade and roll.
    slotDetail_->setCurrentIndex(boardSlot_ >= 8 ? 8 + baseSlot : graft >= 0 ? 10 + graft : boardSlot_);
    detailBox_->setVisible(slotFilled);
    settlePicks();
    refreshModDps();
}

// Lays the picker's new rows out now. Qt shows a row added to a visible list only with the next events, and the scroll area
// takes the list's new height another round later: until then the rows are squeezed into the view, their text cut off.
void CraftDialog::settlePicks() {
    for (int i = 0; i < pickLayout_->count(); ++i)
        if (QWidget* row = pickLayout_->itemAt(i)->widget()) row->show();
    pickLayout_->activate();
    QEvent laidOut(QEvent::LayoutRequest);
    QCoreApplication::sendEvent(pickArea_, &laidOut);
}

void CraftDialog::addBaseAffix(const QString& text, const std::vector<double>& values) {
    auto* holder = new QWidget;
    auto* line = new QVBoxLayout(holder);
    line->setContentsMargins(0, 0, 0, 0);
    auto* roll = lineRoll();
    roll->setText(text, values);
    line->addWidget(roll);
    baseAffixes_.push_back(roll);
    placeBaseRolls();
    connect(roll, &RollEditor::changed, this, &CraftDialog::updateSummary);
    updateSummary();
}

// Each base affix's roll on its slot's detail page (8, 9), in order.
void CraftDialog::placeBaseRolls() {
    for (std::size_t i = 0; i < baseAffixes_.size() && i < 2; ++i) {
        QWidget* holder = baseAffixes_[i]->parentWidget();
        if (holder->parentWidget() && holder->parentWidget()->layout()) holder->parentWidget()->layout()->removeWidget(holder);
        baseRollPage_[i]->addWidget(holder);
        holder->show();
    }
}

// Priceless (item level 100) items have up to 2 base affixes and lower item levels none (owner); a Mutation leaves a
// single Corrosion Base affix.
int CraftDialog::maxBaseAffixes() const {
    if (corrosion_->currentData().toString() == "mutation") return 1;
    return ilvl_->currentData().toInt() >= 100 ? 2 : 0;
}

// Organs: legendaries of the slots this limb accepts ("Graftable: Organs with Gloves, Chest Armor affixes").
void CraftDialog::fillOrganLegendaries() {
    const bool wasLoading = loading_;
    loading_ = true;
    organLegendary_->clear();
    organLegendary_->addItem(tr("(None)"), QString());
    const nlohmann::json* t = typeData();
    QStringList slotNames;
    if (kind_->currentIndex() == 1 && t) {
        std::map<std::string, QString> slotOf;   // each legendary's slot, by its slug
        for (const auto& slotName : t->value("graftable", nlohmann::json::array())) {
            slotNames << qs(slotName.get<std::string>());
            for (auto it = data_.gearTypes.begin(); it != data_.gearTypes.end(); ++it)
                if (qs(it.key()).endsWith(slotNames.back()))
                    for (const auto& slug : it->value("legendaries", nlohmann::json::array())) slotOf.emplace(slug.get<std::string>(), slotNames.back());
        }
        std::map<QString, QString> names;   // sorted
        for (const auto& l : data_.legendaries)
            if (const auto slot = slotOf.find(l.value("slug", "")); slot != slotOf.end()) names.emplace(qs(l.value("name", "")), slot->second);
        for (const auto& [name, slot] : names) {
            organLegendary_->addItem(lang::name(name), name);
            organLegendary_->setItemData(organLegendary_->count() - 1, slot, kOrganSlotRole);
        }
    }
    fillOrganTabs(slotNames);
    loading_ = wasLoading;
    fillOrganLines();
}

void CraftDialog::fillOrganLines() {
    for (int i = 0; i < 2; ++i) fillOrganLine(i);
}

// A random option that is several affixes (Unholy Prayer's Blessing: two line ids, after the resistance its base gives) as one
// line an id. A corroded part belongs to the normal one it reads like, numbers aside; an added one to the part before it.
static nlohmann::json splitOption(const nlohmann::json& ids, const QString& text, const QString& corroded) {
    static const QRegularExpression numbers(QStringLiteral("[-+\\d.()\u2013]+"));
    const auto wording = [](QString part) { return part.remove(numbers).simplified(); };
    const QStringList parts = text.split(" | ");
    const int base = static_cast<int>(parts.size()) - static_cast<int>(ids.size());
    nlohmann::json out = nlohmann::json::array();
    if (base < 0) return out;
    std::vector<QStringList> upgraded(static_cast<std::size_t>(parts.size()));
    std::size_t at = 0;
    for (const QString& part : corroded.split(" | ")) {
        for (std::size_t i = 0; i < upgraded.size(); ++i)
            if (wording(part) == wording(parts[static_cast<int>(i)])) at = i;
        upgraded[at] << part;
    }
    for (int i = base; i < parts.size(); ++i)
        out.push_back({{"id", ids[static_cast<std::size_t>(i - base)]}, {"text", ss(parts[i])},
                       {"corroded", ss(upgraded[static_cast<std::size_t>(i)].join(" | "))}});
    return out;
}

nlohmann::json graftableLines(const nlohmann::json& legendary) {
    nlohmann::json out = legendary.value("lines", nlohmann::json::array());
    const nlohmann::json variants = legendary.value("variants", nlohmann::json::object());
    const nlohmann::json ids = legendary.value("pair_ids", nlohmann::json::object());
    std::set<std::string> listed;   // Pantheon's Elegy has a God's Dirge in both its groups
    for (const auto& line : out) listed.insert(line.value("text", ""));
    std::map<std::size_t, std::size_t> put;   // lines put in at each place, so the groups there keep the card's order
    std::vector<std::string> order;
    for (const auto& g : legendary.value("random_order", nlohmann::json::array())) order.push_back(g.get<std::string>());
    for (const auto& [group, _] : variants.items())
        if (group.starts_with("<") && !group.ends_with(" Corroded") && std::find(order.begin(), order.end(), group) == order.end())
            order.push_back(group);
    for (const std::string& group : order) {
        const nlohmann::json options = ids.value(group, nlohmann::json::array());   // most groups have none
        const nlohmann::json texts = variants.value(group, nlohmann::json::array());
        const nlohmann::json corroded = variants.value(group + " Corroded", nlohmann::json::array());
        const std::size_t place = legendary.value("random_at", nlohmann::json::object()).value(group, std::size_t{0});
        std::size_t at = place;
        for (const auto& [p, n] : put)
            if (p <= place) at += n;
        for (std::size_t o = 0; o < texts.size(); ++o) {
            nlohmann::json lines = nlohmann::json::array();
            if (o < options.size() && options[o].size() > 1) {
                lines = splitOption(options[o], qs(texts[o].get<std::string>()), o < corroded.size() ? qs(corroded[o].get<std::string>()) : QString());
            } else {
                nlohmann::json line = {{"text", texts[o]}};
                if (o < corroded.size()) line["corroded"] = corroded[o];
                if (o < options.size() && !options[o].empty()) line["id"] = options[o][0];
                lines.push_back(line);
            }
            for (const auto& line : lines) {
                if (!listed.insert(line.value("text", "")).second) continue;
                out.insert(out.begin() + static_cast<std::ptrdiff_t>(std::min(at++, out.size())), line);
                ++put[place];
            }
        }
    }
    return out;
}

// Organs graft a legendary's non-corroded lines (owner).
void CraftDialog::fillOrganLine(int i) {
    organLine_[i]->clear();
    organLine_[i]->addItem(tr("(None)"), QString());
    if (const nlohmann::json* l = legendaryData(ss(organLegendary_->currentData().toString())))
        for (const auto& line : graftableLines(*l))
            organLine_[i]->addItem(qs(line.value("text", "")), qs(line.value("text", "")));
    organLine_[i]->setEnabled(organLine_[i]->count() > 1);
}

// The grafted line as it is on the limb: its corroded counterpart when the limb's corrosion picked it.
QString CraftDialog::organText(int i) const {
    const QString text = organLine_[i]->currentData().toString();
    if (text.isEmpty() || !organCorroded_[i]->isChecked()) return text;
    if (const nlohmann::json* l = legendaryData(ss(organLegendary_->currentData().toString())))
        for (const auto& line : graftableLines(*l))
            if (qs(line.value("text", "")) == text && line.contains("corroded")) return qs(line["corroded"].get<std::string>());
    return text;
}

const nlohmann::json* CraftDialog::legendaryData(const std::string& name) const {
    return data_.legendaries.contains(name) ? &data_.legendaries[name] : nullptr;
}

QString CraftDialog::legendaryGearType(const std::string& name) const {
    const nlohmann::json* l = legendaryData(name);
    if (!l) return {};
    for (auto it = data_.gearTypes.begin(); it != data_.gearTypes.end(); ++it) {
        const auto& slugs = it->value("legendaries", nlohmann::json::array());
        if (std::find(slugs.begin(), slugs.end(), l->value("slug", "")) != slugs.end()) return qs(it.key());
    }
    return {};
}

void CraftDialog::forEachLegendaryLine(const std::function<void(std::size_t)>& fixed,
                                       const std::function<void(const ChoiceRow&)>& random) const {
    std::size_t next = 0;   // legendaryChoices_ is sorted by its place
    for (std::size_t i = 0; i <= legendaryRolls_.size(); ++i) {
        for (; next < legendaryChoices_.size() && legendaryChoices_[next].at <= static_cast<int>(i); ++next)
            random(legendaryChoices_[next]);
        if (i < legendaryRolls_.size()) fixed(i);
    }
    for (; next < legendaryChoices_.size(); ++next) random(legendaryChoices_[next]);
}

// One random line ("<You have a random Lv. 20 Precise Bonus Damage Aura>"): pick which one the item rolled, from a
// list beside its roll. The "<group> Corroded" list has each option's corroded version, in the same order; one of two
// lines has them joined with " | " (Pantheon's Elegy: "God of Might's Dirge | +(15–20)% additional Skill Area").
void CraftDialog::addLegendaryChoice(const nlohmann::json& legendary, const std::string& group, const nlohmann::json& saved) {
    const nlohmann::json variants = legendary.value("variants", nlohmann::json::object());
    const nlohmann::json options = variants.value(group, nlohmann::json::array());
    const nlohmann::json corrodedList = variants.value(group + " Corroded", nlohmann::json::array());
    ChoiceRow choice{group, new QComboBox, lineRoll(), new QCheckBox(tr("Corroded")), !corrodedList.empty(),
                     legendary.value("random_at", nlohmann::json::object()).value(group, 0), new QListWidget};
    for (std::size_t o = 0; o < options.size(); ++o) {
        const QString text = qs(options[o].get<std::string>());
        choice.pick->addItem(shownText(text), text);
        // Versions of one line that differ only once corroded (Royal Cycle).
        const bool version = std::count(options.begin(), options.end(), options[o]) > 1 && o < corrodedList.size();
        choice.list->addItem(version ? tr("Corrodes to %1").arg(shownText(qs(corrodedList[o].get<std::string>()))) : shownText(text));
    }
    int index = savedOption(legendary, saved);
    if (index < 0) {   // a new line: the first option no other line holds
        index = 0;
        for (int o = 0; o < choice.pick->count(); ++o) {
            const bool held = std::any_of(legendaryChoices_.begin(), legendaryChoices_.end(),
                                          [&](const ChoiceRow& c) { return c.pick->currentData() == choice.pick->itemData(o); });
            if (!held) {
                index = o;
                break;
            }
        }
    }
    choice.pick->setCurrentIndex(std::clamp(index, 0, std::max(0, choice.pick->count() - 1)));
    choice.list->setCurrentRow(choice.pick->currentIndex());
    choice.corroded->setChecked(saved.is_object() && saved.value("corroded", false));
    choice.corroded->setEnabled(!corrodedList.empty());
    auto show = [choice, options, corrodedList](const std::vector<double>* values) {   // none: a new pick
        const int i = choice.pick->currentIndex();
        QString text;
        if (choice.corroded->isChecked() && i >= 0 && i < static_cast<int>(corrodedList.size()))
            text = qs(corrodedList[i].get<std::string>());
        else if (i >= 0 && i < static_cast<int>(options.size()))
            text = qs(options[i].get<std::string>());
        if (values) choice.roll->setText(text, *values);
        else choice.roll->setText(text);
    };
    const std::vector<double> savedValues = saved.is_object() ? valuesOf(saved) : std::vector<double>{};
    show(saved.is_object() ? &savedValues : nullptr);
    auto* head = new QWidget;
    auto* row = new QHBoxLayout(head);
    row->setContentsMargins(0, 0, 0, 0);
    // "A Random Curse Affix 2": a second random line under the same heading, with options of its own (Verdant Steps).
    static const QRegularExpression number(QStringLiteral(" \\d+$"));
    row->addWidget(new QLabel(shownText(qs(group.substr(1, group.size() - 2)).remove(number))));
    row->addSpacing(12);
    row->addWidget(choice.corroded);
    choice.pick->hide();   // the list under the roll picks; the box keeps the choice
    row->addWidget(choice.pick);
    row->addStretch();
    choice.list->setObjectName("legendaryChoiceList");
    choice.list->setMinimumWidth(280);
    const int rowHeight = std::max(18, choice.list->sizeHintForRow(0));
    choice.list->setFixedHeight(std::min(16, choice.list->count()) * rowHeight + 2 * choice.list->frameWidth() + 2);
    auto* wrap = new QWidget;   // the pick, its roll and its options; deleting it takes them all
    auto* v = new QVBoxLayout(wrap);
    v->setContentsMargins(0, 0, 0, 0);
    v->addWidget(head);
    v->addWidget(choice.roll);
    v->addWidget(new QLabel(tr("Rolled from:")));
    v->addWidget(choice.list);
    legendaryLines_->addWidget(wrap);
    connect(choice.list, &QListWidget::currentRowChanged, choice.pick, [pick = choice.pick](int r) {
        if (r >= 0) pick->setCurrentIndex(r);
    });
    connect(choice.pick, &QComboBox::currentIndexChanged, this, [this, show, list = choice.list](int i) {
        if (list->currentRow() != i) list->setCurrentRow(i);
        show(nullptr);
        refreshChoiceDuplicates();
        updateSummary();
    });
    connect(choice.corroded, &QCheckBox::toggled, this, [this, show] {
        show(nullptr);
        refreshLegendaryCorrosion();
    });
    connect(choice.roll, &RollEditor::changed, this, &CraftDialog::updateSummary);
    legendaryChoices_.push_back(choice);
}

// Greys each option another random line holds, in that line's list and box (Pantheon's Elegy never rolls one Dirge
// twice). A legendary with random_repeats (False God's Skin: owner, 2026-12-09, issue #15) can roll one option on
// several lines, so nothing is greyed. The theme gives lists one text colour, which hides a disabled item: a greyed
// one gets the muted colour too.
void CraftDialog::refreshChoiceDuplicates() {
    for (const ChoiceRow& c : legendaryChoices_) {
        auto* model = qobject_cast<QStandardItemModel*>(c.pick->model());
        for (int o = 0; o < c.pick->count(); ++o) {
            const QString option = c.pick->itemData(o).toString();
            const bool held = !choiceRepeats_ &&
                              std::any_of(legendaryChoices_.begin(), legendaryChoices_.end(), [&](const ChoiceRow& other) {
                                  return other.pick != c.pick && other.pick->currentData().toString() == option;
                              });
            if (model && model->item(o)) model->item(o)->setEnabled(!held);
            if (QListWidgetItem* item = c.list->item(o)) {
                item->setFlags(held ? item->flags() & ~Qt::ItemIsEnabled : item->flags() | Qt::ItemIsEnabled);
                item->setForeground(held ? QBrush(theme::current().muted) : QBrush());
                item->setToolTip(held ? tr("Already on another line of this item: it never rolls one twice") : QString());
            }
        }
    }
}

// A legendary's implicit lines stay as they are; each other line has exactly one corroded counterpart,
// which Arrogance (1 line) or Desecration (2 lines) switches to. Mutation adds a Corrosion Base affix of
// the legendary's gear type (owner).
// A lower tier (lower-level legendaries; legendary_tiers.json) is the line's other version: it cannot be corroded too.
void CraftDialog::addLegendaryLine(const nlohmann::json& line, const nlohmann::json& saved) {
    const bool corroded = saved.is_object() && saved.value("corroded", false);
    const int lowerTiers = static_cast<int>(line.value("lower", nlohmann::json::array()).size());
    const int tier = corroded ? 0 : std::clamp(saved.is_object() ? saved.value("tier", 1) : 1, 1, 1 + lowerTiers);
    auto* holder = new QWidget;
    auto* row = new QHBoxLayout(holder);
    row->setContentsMargins(0, 0, 0, 0);
    auto* roll = lineRoll();
    auto* box = new QCheckBox(tr("Corroded"));
    box->setChecked(corroded);
    box->setEnabled(line.contains("corroded") && tier <= 1);
    if (saved.is_object()) roll->setText(qs(legendaryLineText(line, tier)), valuesOf(saved));
    else roll->setText(qs(legendaryLineText(line, tier)));   // a new legendary
    row->addWidget(roll, 1);
    QComboBox* tierBox = nullptr;
    if (lowerTiers > 0) {
        tierBox = new QComboBox;
        tierBox->setToolTip(tr("Lower-level legendaries roll lower versions of some lines"));
        for (int t = 1; t <= 1 + lowerTiers; ++t) tierBox->addItem(tr("Tier %1").arg(t), t);
        tierBox->setCurrentIndex(std::max(0, tier - 1));
        row->addWidget(tierBox);
    }
    row->addWidget(box);
    legendaryLines_->addWidget(holder);
    legendaryRolls_.push_back(roll);
    legendaryCorroded_.push_back(box);
    legendaryTier_.push_back(tierBox);
    legendaryLineData_.push_back(line);
    connect(roll, &RollEditor::changed, this, &CraftDialog::updateSummary);
    connect(box, &QCheckBox::toggled, this, [this, roll, line, tierBox](bool on) {
        if (tierBox) tierBox->setEnabled(!on);
        roll->setText(qs(legendaryLineText(line, on ? 0 : tierBox ? tierBox->currentData().toInt() : 1)));
        refreshLegendaryCorrosion();
    });
    if (tierBox) {
        tierBox->setEnabled(!corroded);
        connect(tierBox, &QComboBox::currentIndexChanged, this, [this, roll, line, tierBox](int) {
            roll->setText(qs(legendaryLineText(line, tierBox->currentData().toInt())));
            refreshLegendaryCorrosion();
        });
    }
}

void CraftDialog::fillLegendaryLines(const nlohmann::json& saved) {
    // Deleted now, not later: a dialog opened with exec() would keep showing rows whose deletion waits for the
    // outer event loop (a saved legendary first fills the default one's rows, then its own).
    for (RollEditor* r : legendaryImplicit_) delete r;
    for (RollEditor* r : legendaryRolls_) delete r->parentWidget();
    for (const ChoiceRow& c : legendaryChoices_) delete c.roll->parentWidget();
    legendaryChoices_.clear();
    legendaryImplicit_.clear();
    legendaryRolls_.clear();
    legendaryCorroded_.clear();
    legendaryTier_.clear();
    legendaryLineData_ = nlohmann::json::array();
    const nlohmann::json* l = legendaryData(ss(legendaryKey()));
    choiceRepeats_ = l && l->value("random_repeats", false);
    nlohmann::json lines = saved.is_object() ? saved.value("lines", nlohmann::json::array()) : nlohmann::json::array();
    // What a line the item has no entry for starts with: null on a new legendary (the default roll), an empty entry on a
    // saved one (the top of its ranges, as before the setting).
    const nlohmann::json missing = saved.is_object() && saved.contains("lines") ? nlohmann::json::object() : nlohmann::json();
    if (l) {
        for (const auto& text : l->value("implicit", nlohmann::json::array())) {
            auto* roll = lineRoll();
            roll->setText(qs(text.get<std::string>()));
            legendaryLines_->addWidget(roll);
            legendaryImplicit_.push_back(roll);
        }
        // A random line ("<You have a random Lv. 20 Precise Bonus Damage Aura>"): pick which one the item rolled.
        const nlohmann::json variants = l->value("variants", nlohmann::json::object());
        const nlohmann::json savedChoices = saved.is_object() ? saved.value("choices", nlohmann::json::array()) : nlohmann::json::array();
        // Its random lines in the card's order (legendaries.json random_order), a repeated one each time (Pantheon's
        // Elegy: the Six Gods Dirge, then two Six Gods and Lesser Deities Dirges); else each group once. Saved picks
        // go to a group's lines in order.
        std::vector<std::string> groups;
        for (const auto& g : l->value("random_order", nlohmann::json::array()))
            if (g.is_string() && variants.contains(g.get<std::string>())) groups.push_back(g.get<std::string>());
        if (groups.empty())
            for (auto it = variants.begin(); it != variants.end(); ++it)
                if (!it.key().empty() && it.key()[0] == '<' && !it.key().ends_with(" Corroded")) groups.push_back(it.key());
        std::map<std::string, int> used;
        for (const std::string& group : groups) {
            const int k = used[group]++;
            int seen = 0;
            nlohmann::json pick = missing;
            for (const auto& c : savedChoices)
                if (c.value("group", "") == group && seen++ == k) pick = c;
            addLegendaryChoice(*l, group, pick);
        }
        refreshChoiceDuplicates();
        // Saved when the alternatives were lines of their own, where the random line now sits (Oathkeeper's three
        // elements first, Law of Greed's three Max Spell Burst lines third): the other lines keep their rolls.
        const std::size_t defs = l->value("lines", nlohmann::json::array()).size();
        if (l->contains("pair_ids") && savedChoices.empty() && lines.size() > defs) {
            int at = 0;
            const nlohmann::json randomAt = l->value("random_at", nlohmann::json::object());   // named: items() of a temporary dangles
            for (const auto& [_, a] : randomAt.items()) at = a.get<int>();
            const auto from = lines.begin() + std::min<std::ptrdiff_t>(at, static_cast<std::ptrdiff_t>(defs));
            lines.erase(from, from + static_cast<std::ptrdiff_t>(lines.size() - defs));
        }
        std::size_t i = 0;
        for (const auto& line : l->value("lines", nlohmann::json::array())) {
            addLegendaryLine(line, i < lines.size() && lines[i].is_object() ? lines[i] : missing);
            ++i;
        }
        // Random lines go where the game shows them among the fixed lines (Immolating World's last).
        std::stable_sort(legendaryChoices_.begin(), legendaryChoices_.end(),
                         [](const ChoiceRow& a, const ChoiceRow& b) { return a.at < b.at; });
        for (const ChoiceRow& c : legendaryChoices_) legendaryLines_->removeWidget(c.roll->parentWidget());
        int placed = 0;
        for (const ChoiceRow& c : legendaryChoices_)
            legendaryLines_->insertWidget(static_cast<int>(legendaryImplicit_.size()) + c.at + placed++, c.roll->parentWidget());
    }
    buildLegendaryBoard();
    // Mutation choices: the Corrosion Base affixes of the legendary's gear type.
    legendaryMutation_->clear();
    legendaryMutation_->addItem(tr("(None)"), QString());
    const std::string type = ss(legendaryGearType(ss(legendaryKey())));
    if (data_.gearTypes.contains(type))
        for (const auto& a : data_.gearTypes[type]["corrosion_base"])
            legendaryMutation_->addItem(shownText(qs(a.get<std::string>())), qs(a.get<std::string>()));
    if (saved.is_object() && saved.contains("mutation")) {
        legendaryMutation_->setCurrentIndex(std::max(0, legendaryMutation_->findData(qs(saved["mutation"].value("text", "")))));
        legendaryMutationRoll_->setText(legendaryMutationRoll_->text(), valuesOf(saved["mutation"]));
    }
    // Aember Bases: the same Corrosion Base affixes, up to 4.
    const nlohmann::json savedAember = saved.is_object() ? saved.value("aember", nlohmann::json::array()) : nlohmann::json::array();
    for (std::size_t i = 0; i < aemberPick_.size(); ++i) {
        QSignalBlocker block(aemberPick_[i]);
        aemberPick_[i]->clear();
        aemberPick_[i]->addItem(tr("(None)"), QString());
        for (int j = 1; j < legendaryMutation_->count(); ++j)
            aemberPick_[i]->addItem(legendaryMutation_->itemText(j), legendaryMutation_->itemData(j));
        const nlohmann::json one = i < savedAember.size() ? savedAember[i] : nlohmann::json::object();
        aemberPick_[i]->setCurrentIndex(std::max(0, aemberPick_[i]->findData(qs(one.value("text", "")))));
        aemberRoll_[i]->setText(aemberPick_[i]->currentData().toString(), valuesOf(one));
    }
    // Only a Matchless Legendary Glove can come from First Aember; First Aember itself holds the Aember Bases its
    // Mutations added (tlidb: "Does not remove Base Affixes on gear during Mutate Corrosion, and adds 1 Aember Base
    // Affix, up to 4").
    if (auto* model = qobject_cast<QStandardItemModel*>(corrosion_->model()))
        if (const int at = corrosion_->findData("aember"); at >= 0) {
            corrosion_->setItemText(at, firstAember() ? tr("First Aember Mutations (keeps base affixes, Aember Bases up to 4)")
                                                      : tr("Made from First Aember (Aember Bases, up to 3 affixes +1 tier)"));
            model->item(at)->setEnabled(aemberAllowed());
            if (!aemberAllowed() && corrosion_->currentIndex() == at) corrosion_->setCurrentIndex(0);
        }
    refreshLegendaryCorrosion();
}

bool CraftDialog::firstAember() const {
    const nlohmann::json* l = legendaryData(ss(legendaryKey()));
    return l && l->value("slug", "") == "First_Aember";
}

bool CraftDialog::aemberAllowed() const {
    const nlohmann::json* l = legendaryData(ss(legendaryKey()));
    if (!l) return false;
    if (firstAember()) return true;
    const std::string type = ss(legendaryGearType(l->value("name", "")));
    if (!type.ends_with("Gloves") || !data_.gearTypes.contains(type)) return false;
    const auto& matchless = data_.gearTypes[type].value("matchless", nlohmann::json::array());
    return std::find(matchless.begin(), matchless.end(), l->value("slug", "")) != matchless.end();
}

// ASSUMED (owner, 2026-10-29): made from First Aember, the legendary loses its implicit only when a Mutation added Aember
// Bases (Mia's Israfel's Laws has no "+120 gear Energy Shield"). First Aember itself keeps its Base Affixes (tlidb).
bool CraftDialog::aemberDropsImplicit() const {
    return corrosion_->currentData().toString() == "aember" && !firstAember() &&
           std::any_of(aemberRoll_.begin(), aemberRoll_.end(), [](const RollEditor* r) { return !r->text().isEmpty(); });
}

void CraftDialog::refreshLegendaryCorrosion() {
    const std::string corrosion = ss(corrosion_->currentData().toString());
    const int allowed = corrosion == "arrogance" ? 1 : corrosion == "desecration" ? 2 : corrosion == "aember" ? 3 : 0;
    int used = 0;
    std::vector<QCheckBox*> boxes = legendaryCorroded_;   // random lines count toward the corroded limit too
    for (const ChoiceRow& c : legendaryChoices_) boxes.push_back(c.corroded);
    for (QCheckBox* box : boxes) {
        if (box->isChecked() && used >= allowed) box->setChecked(false);
        used += box->isChecked();
    }
    for (std::size_t i = 0; i < legendaryCorroded_.size(); ++i)
        legendaryCorroded_[i]->setEnabled(legendaryLineData_[i].contains("corroded") &&
                                          (legendaryCorroded_[i]->isChecked() || (used < allowed && legendaryTier(i) <= 1)));
    for (const ChoiceRow& c : legendaryChoices_)
        c.corroded->setEnabled(c.canCorrode && (c.corroded->isChecked() || used < allowed));
    legendaryMutationBox_->setVisible(kind_->currentIndex() == 2 && corrosion == "mutation");
    legendaryAemberBox_->setVisible(kind_->currentIndex() == 2 && corrosion == "aember");
    updateSummary();
}

void CraftDialog::updateSummary() {
    if (loading_ || cardOnly_) return;
    int pre = 0, suf = 0, advanced = 0, ultimate = 0, upgrades = 0;
    for (std::vector<AffixRow>* rows : {&prefixes_, &suffixes_})
        for (AffixRow& row : *rows) {
            if (row.family->currentIndex() <= 0) continue;
            (rows == &prefixes_ ? pre : suf)++;
            const QString lib = row.family->currentData(Qt::UserRole + 1).toString();
            advanced += lib == "Advanced";
            ultimate += lib == "Ultimate";
            upgrades += row.upgrade->currentIndex() > 0;
        }
    QString text;
    if (kind_->currentIndex() != 2)
        text = QString("Prefixes %1/3 · Suffixes %2/3 · Advanced %3/2 · Ultimate %4/2 · Corrosion upgrades %5")
                   .arg(pre).arg(suf).arg(advanced).arg(ultimate).arg(upgrades);
    QStringList lines;
    for (const QString& l : resolvedLines()) lines << l.toHtmlEscaped();
    text += "<br><i>" + lines.join("<br>") + "</i>";
    summary_->setText(text);
    refreshHeader();
    refreshEnergy();
    refreshBoard();
    refreshLegendaryBoard();
    if (dpsStrip_) dpsStrip_->schedule();
    refreshModDps();
    if (undo_) undo_->note();
}

QStringList CraftDialog::resolvedLines() const {
    QStringList out;
    for (const auto& [line, source] : resolvedParts()) out << line;
    return out;
}

// Where each line of `lines` comes from, for a shared build's reported ids (TLI Companion's request, 2026-12-09): the
// section and the entry's place in the craft block's list of it (prefixes, suffixes, base_affixes, ... as craftJson
// writes them, empty rows left out). A part of several lines (" | ") gives each the same one. A graft also has its `side`,
// "prefix" or "suffix": it takes one of that side's three places.
nlohmann::json CraftDialog::lineSections() const {
    nlohmann::json out = nlohmann::json::array();
    std::vector<std::string> sides;   // of each graft, as resolvedParts counts them
    for (int i = 0; i < 2; ++i)
        if (!organRoll_[i]->text().isEmpty()) sides.push_back(ss(organSlot_[i]->currentData().toString().section(':', 0, 0)));
    for (const auto& [line, source] : resolvedParts()) {
        out.push_back({{"section", source.first}, {"at", source.second}});
        if (source.first == "graft") out.back()["side"] = sides[static_cast<std::size_t>(source.second)];
    }
    return out;
}

std::vector<std::pair<QString, std::pair<std::string, int>>> CraftDialog::resolvedParts() const {
    std::vector<std::pair<QString, std::pair<std::string, int>>> out;
    auto add = [&out](const QString& s, const std::string& section, int at) {
        for (const QString& part : s.split(" | "))
            if (!part.trimmed().isEmpty()) out.push_back({part.trimmed(), {section, at}});
    };
    // Each kind of filled entry counted as craftJson lists it.
    auto filled = [&add](const std::vector<RollEditor*>& rolls, const std::string& section) {
        int at = 0;
        for (const RollEditor* r : rolls)
            if (!r->text().isEmpty()) add(r->resolved(), section, at++);
    };
    if (kind_->currentIndex() == 2) {
        // Made from First Aember with Aember Bases, the implicit is gone (aemberDropsImplicit).
        if (!aemberDropsImplicit())
            for (std::size_t i = 0; i < legendaryImplicit_.size(); ++i)
                add(legendaryImplicit_[i]->resolved(), "implicit", static_cast<int>(i));
        int choice = 0;
        forEachLegendaryLine([&](std::size_t i) { add(legendaryRolls_[i]->resolved(), "legendary", static_cast<int>(i)); },
                             [&](const ChoiceRow& c) { add(c.roll->resolved(), "choice", choice++); });
        if (corrosion_->currentData().toString() == "mutation" && !legendaryMutationRoll_->text().isEmpty())
            add(legendaryMutationRoll_->resolved(), "mutation", 0);
        if (corrosion_->currentData().toString() == "aember") filled(aemberRoll_, "aember");
        if (!blendingRoll_->text().isEmpty()) add(blendingRoll_->resolved(), "blending", 0);
        return out;
    }
    if (const nlohmann::json* t = typeData()) {
        const QString base = base_->currentData().toString();
        for (const auto& b : t->value("bases", nlohmann::json::array()))
            if (qs(b.value("name", "")) == base) {
                int at = 0;
                for (const auto& l : b["lines"]) add(qs(l.get<std::string>()), "base", at++);
            }
    }
    for (std::size_t i = 0; i < baseAffixes_.size(); ++i) add(baseAffixes_[i]->resolved(), "base_affix", static_cast<int>(i));
    for (auto [rows, section] : {std::pair{&prefixes_, "prefix"}, std::pair{&suffixes_, "suffix"}}) {
        int at = 0;
        for (const AffixRow& row : *rows)
            if (row.family->currentIndex() > 0) add(row.roll->resolved(), section, at++);
    }
    if (!blendingRoll_->text().isEmpty()) add(blendingRoll_->resolved(), "blending", 0);
    if (!towerRoll_->text().isEmpty()) add(towerRoll_->resolved(), "tower", 0);
    if (kind_->currentIndex() == 1) filled(std::vector<RollEditor*>(std::begin(organRoll_), std::end(organRoll_)), "graft");
    return out;
}

nlohmann::json craftLineSections(const CraftData& data, const nlohmann::json& item) {
    if (!item.is_object() || !item.contains("craft") || !item["craft"].is_object()) return nullptr;
    // Kept by item: making a Crafter takes ~0.2 s, and the Upgrades tab asks for the same worn items at each search.
    static std::map<std::string, nlohmann::json> known;
    std::string key = item.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    if (const auto it = known.find(key); it != known.end()) return it->second;
    if (known.size() > 200) known.clear();
    nlohmann::json& out = known[std::move(key)];   // null unless it is found below
    const CraftDialog dialog(data, qs(item.value("slot", "")), item);
    const nlohmann::json again = dialog.item();
    // Only when the Crafter gives the item's own lines back: else the places could be wrong.
    if (again.value("lines", nlohmann::json::array()) != item.value("lines", nlohmann::json::array())) return nullptr;
    return out = dialog.lineSections();
}

// A base affix's tier as tlidb marks it (scraper `gear`); a Corrosion Base affix (Mutation) is corroded.
int CraftDialog::baseAffixTier(const QString& text, bool* corroded) const {
    if (corroded) *corroded = false;
    if (const nlohmann::json* t = typeData())
        for (const std::string key : {"base_affixes", "corrosion_base"}) {
            const auto& list = t->value(key, nlohmann::json::array());
            const auto& tiers = t->value(key + "_tiers", nlohmann::json::array());
            for (std::size_t i = 0; i < list.size(); ++i)
                if (qs(list[i].get<std::string>()) == text) {
                    if (corroded) *corroded = key == "corrosion_base";
                    return i < tiers.size() && tiers[i].is_number_integer() ? tiers[i].get<int>() : 2;
                }
        }
    return 2;
}

// The same lines as resolvedLines, grouped and labelled for the Gear tab's item card.
std::vector<CraftDialog::CardRow> CraftDialog::cardRows() const {
    std::vector<CardRow> out;
    auto lines = [](const QString& s) {
        QStringList parts;
        for (const QString& part : s.split(" | "))
            if (!part.trimmed().isEmpty()) parts << part.trimmed();
        return parts.join('\n');
    };
    auto addText = [&](const QString& s, const QString& ranged, const QString& kind, int tier = 0, bool corroded = false) {
        if (!lines(s).isEmpty()) out.push_back({lines(s), kind, tier, corroded, lines(ranged)});
    };
    auto add = [&](const RollEditor* r, const QString& kind, int tier = 0, bool corroded = false) {
        addText(r->resolved(), r->ranged(), kind, tier, corroded);
    };
    if (kind_->currentIndex() == 2) {
        if (!aemberDropsImplicit())
            for (const RollEditor* r : legendaryImplicit_) add(r, "implicit");
        forEachLegendaryLine([&](std::size_t i) { add(legendaryRolls_[i], "legendary", 0, legendaryCorroded_[i]->isChecked()); },
                             [&](const ChoiceRow& c) { add(c.roll, "choice", 0, c.corroded->isChecked()); });
        // A Mutation adds a Corrosion Base affix (all T0 on tlidb); ASSUMED: Aember Bases show the same way.
        if (corrosion_->currentData().toString() == "mutation" && !legendaryMutationRoll_->text().isEmpty())
            add(legendaryMutationRoll_, "mutation", 0, true);
        if (corrosion_->currentData().toString() == "aember")
            for (const RollEditor* r : aemberRoll_)
                if (!r->text().isEmpty()) add(r, "aember", 0, true);
        if (!blendingRoll_->text().isEmpty()) add(blendingRoll_, "blending");
        return out;
    }
    if (const nlohmann::json* t = typeData()) {
        const QString base = base_->currentData().toString();
        for (const auto& b : t->value("bases", nlohmann::json::array()))
            if (qs(b.value("name", "")) == base)
                for (const auto& l : b["lines"]) addText(qs(l.get<std::string>()), qs(l.get<std::string>()), "base");
    }
    for (const RollEditor* r : baseAffixes_) {
        bool corroded = false;
        const int tier = baseAffixTier(r->text(), &corroded);
        add(r, "base_affix", tier, corroded);
    }
    // A corrosion upgrade raises the affix's tier and marks it corroded. A Vorax limb's grafts sit in the affix slot
    // they rolled on, named after their legendary ("Silent Avowal:Absolve My Sin"; owner, 2026-10-31): the card lists
    // each side in the board's slot order.
    for (const bool suffix : {false, true})
        for (int at = 0; at < 3; ++at) {
            const int slot = (suffix ? 3 : 0) + at;
            if (const int g = graftAt(slot); g >= 0) {
                const QString from = organLegendary_->currentData().toString() + ":";
                addText(from + organRoll_[g]->resolved(), from + organRoll_[g]->ranged(), "organ", 0, organCorroded_[g]->isChecked());
                out.back().suffix = suffix;
            }
            // An affix under a graft only on an over-full side (see reflowGrafts): the card still lists it.
            if (const AffixRow& row = rowAt(slot); row.family->currentIndex() > 0) {
                add(row.roll, "affix", tierRank(ss(row.tier->currentData().toString())) - row.upgrade->currentIndex(),
                    row.upgrade->currentIndex() > 0);
                out.back().suffix = suffix;
            }
        }
    if (!blendingRoll_->text().isEmpty()) add(blendingRoll_, "blending");
    // A Sequence takes T1's colour, an Advanced one T0's (owner, 2026-10-31).
    if (!towerRoll_->text().isEmpty()) add(towerRoll_, "tower", advancedSequence() ? 0 : 1);
    return out;
}

QString CraftDialog::gearTypeName() const {
    if (kind_->currentIndex() == 2) return legendaryGearType(ss(legendaryKey()));
    return typeKey();
}

int CraftDialog::requiredLevel() const {
    if (kind_->currentIndex() != 0) return 0;
    if (const nlohmann::json* t = typeData())
        for (const auto& b : t->value("bases", nlohmann::json::array()))
            if (qs(b.value("name", "")) == base_->currentData().toString()) return b.value("level", 0);
    return 0;
}

// keepEmptyRows (Undo's steps): an empty affix row stays in its place as family 0, so each affix comes back in its slot
// (a saved item lists the filled ones only).
nlohmann::json CraftDialog::craftJson(bool keepEmptyRows) const {
    nlohmann::json c = {{"kind", kind_->currentIndex() == 0 ? "crafted" : kind_->currentIndex() == 1 ? "vorax" : "legendary"}};
    if (kind_->currentIndex() == 2) {
        nlohmann::json lines = nlohmann::json::array();
        for (std::size_t i = 0; i < legendaryRolls_.size(); ++i) {
            lines.push_back({{"corroded", legendaryCorroded_[i]->isChecked()}, {"values", legendaryRolls_[i]->values()}});
            if (!legendaryCorroded_[i]->isChecked() && legendaryTier(i) > 1) lines.back()["tier"] = legendaryTier(i);
        }
        c["legendary"] = {{"name", ss(legendaryKey())}, {"lines", lines}};
        if (!legendaryChoices_.empty()) {
            c["legendary"]["choices"] = nlohmann::json::array();
            for (const ChoiceRow& r : legendaryChoices_)
                c["legendary"]["choices"].push_back({{"group", r.group}, {"index", r.pick->currentIndex()},
                                                     {"option", ss(r.pick->currentData().toString())},
                                                     {"corroded", r.corroded->isChecked()}, {"values", r.roll->values()}});
        }
        c["corrosion"] = ss(corrosion_->currentData().toString());
        if (c["corrosion"] == "mutation" && !legendaryMutationRoll_->text().isEmpty())
            c["legendary"]["mutation"] = rollJson(legendaryMutationRoll_);
        if (c["corrosion"] == "aember") {
            c["legendary"]["aember"] = nlohmann::json::array();
            for (const RollEditor* r : aemberRoll_)
                if (!r->text().isEmpty()) c["legendary"]["aember"].push_back(rollJson(r));
        }
        if (!blendingRoll_->text().isEmpty()) c["blending"] = rollJson(blendingRoll_);
        return c;
    }
    c["type"] = ss(typeKey());
    c["base"] = ss(base_->currentData().toString());
    c["ilvl"] = ilvl_->currentData().toInt();
    c["corrosion"] = ss(corrosion_->currentData().toString());
    c["base_affixes"] = nlohmann::json::array();
    for (const RollEditor* r : baseAffixes_) c["base_affixes"].push_back(rollJson(r));
    for (auto [rows, key] : {std::pair{&prefixes_, "prefixes"}, std::pair{&suffixes_, "suffixes"}}) {
        c[key] = nlohmann::json::array();
        for (const AffixRow& row : *rows) {
            if (row.family->currentIndex() <= 0) {
                if (keepEmptyRows)
                    c[key].push_back({{"family", 0}, {"tier", ""}, {"upgrade", 0}, {"values", nlohmann::json::array()}});
                continue;
            }
            c[key].push_back({{"family", row.family->currentData().toLongLong()},
                              {"tier", ss(row.tier->currentData().toString())},
                              {"upgrade", row.upgrade->currentIndex()},
                              {"values", row.roll->values()}});
        }
    }
    if (!blendingRoll_->text().isEmpty()) c["blending"] = rollJson(blendingRoll_);
    if (!towerRoll_->text().isEmpty()) c["tower"] = rollJson(towerRoll_);
    if (kind_->currentIndex() == 1 && !organLegendary_->currentData().toString().isEmpty()) {
        c["organ"] = {{"legendary", ss(organLegendary_->currentData().toString())}, {"lines", nlohmann::json::array()}};
        for (int i = 0; i < 2; ++i) {
            if (organRoll_[i]->text().isEmpty()) continue;
            nlohmann::json line = rollJson(organRoll_[i]);
            line["text"] = ss(organLine_[i]->currentData().toString());   // the non-corroded line
            line["corroded"] = organCorroded_[i]->isChecked();
            // Its lines as the item's "lines" hold them, so the engine knows them (a graft goes inactive while its
            // legendary is worn).
            line["resolved"] = nlohmann::json::array();
            for (const QString& l : organRoll_[i]->resolved().split(" | "))
                if (!l.trimmed().isEmpty()) line["resolved"].push_back(ss(l.trimmed()));
            const QStringList slot = organSlot_[i]->currentData().toString().split(':');
            line["side"] = ss(slot.value(0));
            line["at"] = slot.value(1).toInt();
            c["organ"]["lines"].push_back(line);
        }
    }
    return c;
}

// Restores a previously crafted item, choice by choice.
void CraftDialog::loadCraft(const nlohmann::json& c) {
    loading_ = true;
    const std::string kind = c.value("kind", "crafted");
    kind_->setCurrentIndex(kind == "vorax" ? 1 : kind == "legendary" ? 2 : 0);
    loading_ = false;
    fillTypes();
    loading_ = true;
    if (kind == "legendary") {
        const auto& l = c.value("legendary", nlohmann::json::object());
        legendary_->setCurrentIndex(std::max(0, legendary_->findData(qs(l.value("name", "")))));
        corrosion_->setCurrentIndex(std::max(0, corrosion_->findData(qs(c.value("corrosion", "none")))));
        loading_ = false;
        fillLegendaryLines(l);
        if (c.contains("blending")) {
            blending_->setCurrentIndex(std::max(0, blending_->findData(qs(c["blending"].value("text", "")))));
            blendingRoll_->setText(blendingRoll_->text(), valuesOf(c["blending"]));
        }
        updateSummary();
        return;
    }
    if (const int at = type_->findData(qs(c.value("type", ""))); at >= 0) type_->setCurrentIndex(at);
    loading_ = false;
    typeChanged();
    loading_ = true;
    base_->setCurrentIndex(std::max(0, base_->findData(qs(c.value("base", "")))));
    // The game's item level (an import's, 1 to 100+) in the bracket it falls in: 90 is an 86+ item (owner's rings, Lv. 88 and
    // 90, came in as 82 and lost their T1 affixes to T2, 2026-11-25).
    const int level = c.value("ilvl", 100);
    ilvl_->setCurrentIndex(level >= 100 ? 2 : level >= 86 ? 1 : 0);
    corrosion_->setCurrentIndex(std::max(0, corrosion_->findData(qs(c.value("corrosion", "none")))));
    loading_ = false;
    for (const auto& a : c.value("base_affixes", nlohmann::json::array()))
        addBaseAffix(qs(a.value("text", "")), valuesOf(a));

    // Affix rows: set the families first (choices depend on each other), then tiers and values.
    for (auto [rows, key] : {std::pair{&prefixes_, "prefixes"}, std::pair{&suffixes_, "suffixes"}}) {
        const auto& saved = c.value(key, nlohmann::json::array());
        for (std::size_t i = 0; i < saved.size() && i < rows->size(); ++i) {
            AffixRow& row = (*rows)[i];
            row.family->addItem("saved", saved[i].value("family", 0LL));   // never shown: a placeholder so the refresh keeps it
            row.family->setCurrentIndex(row.family->count() - 1);
        }
    }
    refreshAffixChoices();
    loading_ = true;
    for (auto [rows, key] : {std::pair{&prefixes_, "prefixes"}, std::pair{&suffixes_, "suffixes"}}) {
        const auto& saved = c.value(key, nlohmann::json::array());
        for (std::size_t i = 0; i < saved.size() && i < rows->size(); ++i) {
            AffixRow& row = (*rows)[i];
            row.tier->setCurrentIndex(std::max(0, row.tier->findData(qs(saved[i].value("tier", "")))));
            row.upgrade->setCurrentIndex(saved[i].value("upgrade", 0));
        }
    }
    loading_ = false;
    refreshAffixChoices();
    for (auto [rows, key] : {std::pair{&prefixes_, "prefixes"}, std::pair{&suffixes_, "suffixes"}}) {
        const auto& saved = c.value(key, nlohmann::json::array());
        for (std::size_t i = 0; i < saved.size() && i < rows->size(); ++i)
            (*rows)[i].roll->setText((*rows)[i].roll->text(), valuesOf(saved[i]));
    }
    if (c.contains("blending")) {
        blending_->setCurrentIndex(std::max(0, blending_->findData(qs(c["blending"].value("text", "")))));
        blendingRoll_->setText(blendingRoll_->text(), valuesOf(c["blending"]));
    }
    if (c.contains("tower")) {
        tower_->setCurrentIndex(std::max(0, tower_->findData(qs(c["tower"].value("text", "")))));
        towerRoll_->setText(towerRoll_->text(), valuesOf(c["tower"]));
    }
    if (c.contains("organ")) {
        organLegendary_->setCurrentIndex(std::max(0, organLegendary_->findData(qs(c["organ"].value("legendary", "")))));
        const auto& lines = c["organ"]["lines"];
        for (std::size_t i = 0; i < 2 && i < lines.size(); ++i) {
            loading_ = true;
            organCorroded_[i]->setChecked(lines[i].value("corroded", false));
            // Older items have no slot: the first free prefix slots (the owner's Vorax chest has them so), then the
            // suffixes. Set it in the Crafter where the game shows otherwise.
            QString slot;
            if (lines[i].contains("side")) {
                slot = QString("%1:%2").arg(qs(lines[i].value("side", "prefix"))).arg(lines[i].value("at", 0));
            } else {
                int prefixes = 0;
                for (const AffixRow& row : prefixes_) prefixes += row.family->currentIndex() > 0;
                const int earlierPrefixGrafts = i > 0 && organSlot_[0]->currentData().toString().startsWith("prefix") ? 1 : 0;
                slot = prefixes + earlierPrefixGrafts < 3 ? QString("prefix:%1").arg(earlierPrefixGrafts)
                                                          : QString("suffix:%1").arg(i > 0 && !earlierPrefixGrafts ? 1 : 0);
            }
            organSlot_[i]->setCurrentIndex(std::max(0, organSlot_[i]->findData(slot)));
            loading_ = false;
            organLine_[i]->setCurrentIndex(std::max(0, organLine_[i]->findData(qs(lines[i].value("text", "")))));
            organRoll_[i]->setText(organRoll_[i]->text(), valuesOf(lines[i]));
        }
        reflowGrafts();
    }
    updateSummary();
}

nlohmann::json CraftDialog::item() const {
    nlohmann::json out = item_;
    out["slot"] = ss(slot_);
    out["craft"] = craftJson();
    nlohmann::json lines = nlohmann::json::array();
    for (const QString& l : resolvedLines()) lines.push_back(ss(l));
    out["lines"] = lines;
    out["name"] = ss(itemKey());
    return out;
}

// The DPS strip over the OK/Cancel row: the build's DPS with the item as edited worn in its slot, against the build as
// it is (DpsStrip).
void CraftDialog::setDpsPreview(DpsPreview preview) {
    dpsPreview_ = std::move(preview);
    if (!dpsStrip_) {
        dpsStrip_ = new DpsStrip;
        auto* outer = static_cast<QVBoxLayout*>(layout());
        outer->insertWidget(outer->count() - 1, dpsStrip_);   // the dialog's last item is the OK/Cancel row
    }
    if (!dpsPreview_.dps || !dpsPreview_.with) {
        dpsStrip_->setFunctions({}, {});
        if (modDps_) modDps_->setFunctions({}, {});
        return;
    }
    dpsStrip_->setFunctions(dpsPreview_.dps, [this] { return dpsPreview_.with(item()); });
    dpsStrip_->setTitle(tr("DPS with this item in %1").arg(dpsPreview_.slot));
    dpsStrip_->setBase(dpsPreview_.base, dpsPreview_.wornLabel);
    if (!modDps_) {
        modDps_ = new ModDps(this);
        undo_->buttons()->layout()->addWidget(ModDps::ownBox());
    }
    modDps_->setFunctions(dpsPreview_.dps, [this] { return modDpsPass(); });
}

CraftDialog::DpsShown CraftDialog::dpsShown() const {
    if (!dpsStrip_) return {};
    const DpsStrip::Shown s = dpsStrip_->shown();
    return {s.visible, s.pending, s.base, s.now, s.text};
}
