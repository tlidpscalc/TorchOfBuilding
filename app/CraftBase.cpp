// Change base (owner, 2027-01-02: changing an item's base meant making the item again): the button under the crafting
// window's item name opens the New item wizard's base list for the item's slot, and the item moves onto the base picked. On
// the same gear type everything stays. On another one (STR to INT Helmet, one- to two-handed) each affix goes to the one
// that type has with the same words, at the same tier, its roll at the same place in its range; the rest is left out and
// named. Legendaries have no base to change.
#include "CraftDialog.h"

#include "CheckColour.h"
#include "CraftUndo.h"
#include "HeroEditor.h"
#include "ItemSeason.h"
#include "Lang.h"
#include "NewItemWizard.h"

#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

#include <nlohmann/json.hpp>

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

const nlohmann::json& rowsOf(const nlohmann::json& type, const std::string& key) {
    static const nlohmann::json none = nlohmann::json::array();
    const auto it = type.find(key);
    return it != type.end() && it->is_array() ? *it : none;
}

// The family of `now`'s `side` worded as `family` of `was` is, of the same library (Basic, Advanced, ...); 0 when none.
long long sameAffix(const nlohmann::json& was, const nlohmann::json& now, const std::string& side, long long family) {
    std::vector<std::pair<QString, std::string>> worded;
    for (const auto& r : rowsOf(was, side))
        if (r.value("family", 0LL) == family) worded.emplace_back(familyKey(qs(r.value("text", ""))), r.value("library", ""));
    for (const auto& r : rowsOf(now, side))
        if (std::find(worded.begin(), worded.end(), std::pair{familyKey(qs(r.value("text", ""))), r.value("library", "")}) != worded.end())
            return r.value("family", 0LL);
    return 0;
}

// The tier of `family` nearest to `tier` (the same one when it has it).
std::string nearestTier(const nlohmann::json& type, const std::string& side, long long family, const std::string& tier) {
    std::string best = tier;
    int gap = 1000;
    for (const auto& r : rowsOf(type, side)) {
        const std::string t = r.value("tier", "");
        if (r.value("family", 0LL) != family || t == "0+") continue;
        if (const int d = std::abs(qs(t).toInt() - qs(tier).toInt()); d < gap) {
            gap = d;
            best = t;
        }
    }
    return best;
}

} // namespace

// The name, and under it the item's level and slot and the Change base button, with what the last change left out.
void CraftDialog::addNameRows(QVBoxLayout* column) {
    itemInfo_ = new QLabel;
    column->addWidget(itemInfo_);
    if (cardOnly_) return;
    changeBase_ = new QPushButton(tr("Change base..."));
    changeBase_->setToolTip(tr("Put this item's affixes on another base"));
    changeBase_->setAutoDefault(false);
    column->addWidget(changeBase_, 0, Qt::AlignLeft);
    baseNote_ = new QLabel;
    baseNote_->setWordWrap(true);
    baseNote_->hide();
    column->addWidget(baseNote_);
    connect(changeBase_, &QPushButton::clicked, this, &CraftDialog::pickBase);
}

// Crafted gear always has other bases; a Vorax limb only where the body part has two limbs.
void CraftDialog::refreshChangeBase() {
    if (changeBase_) changeBase_->setVisible(kind_->currentIndex() == 0 || (kind_->currentIndex() == 1 && type_->count() > 1));
}

QStringList CraftDialog::baseTypes() const {
    QStringList out;
    for (int i = 0; i < type_->count(); ++i) out << type_->itemData(i).toString();
    return out;
}

void CraftDialog::pickBase() {
    if (!cardMaker_ || kind_->currentIndex() == 2) return;
    NewItemWizard wizard(data_, cardMaker_, this);
    wizard.showBases(baseTypes(), typeKey(), itemKey());
    if (wizard.exec() != QDialog::Accepted || wizard.item().is_null()) return;
    const nlohmann::json craft = wizard.item()["craft"];
    changeBase(qs(craft.value("type", "")), qs(craft.value("base", "")));
}

QStringList CraftDialog::changeBase(const QString& type, const QString& base) {
    QStringList lost;
    const int kind = kind_->currentIndex();
    if (kind == 2 || !baseTypes().contains(type) || (type == typeKey() && base == base_->currentData().toString())) return lost;
    if (undo_) undo_->flush();   // an edit still waiting stays a step of its own
    nlohmann::json craft = craftJson(true);
    craft["base"] = base.toStdString();
    if (type == typeKey()) {
        loadCraft(craft);
        showLost(lost);
        return lost;
    }
    const nlohmann::json& types = kind == 1 ? data_.vorax : data_.gearTypes;
    const nlohmann::json &was = types[typeKey().toStdString()], &now = types[type.toStdString()];
    craft["type"] = type.toStdString();
    struct Roll {
        QString text;
        std::vector<double> values;
    };
    std::vector<Roll> rolls(6);   // the affixes as they were, by slot
    for (int s = 0; s < 6; ++s) {
        const std::string side = s < 3 ? "prefixes" : "suffixes";
        nlohmann::json& a = craft[side][s % 3];
        if (a.value("family", 0LL) == 0) continue;
        rolls[s] = {rowAt(s).roll->text(), rowAt(s).roll->values()};
        const long long family = sameAffix(was, now, side, a["family"].get<long long>());
        a["family"] = family;
        if (family) a["tier"] = nearestTier(now, side, family, a.value("tier", ""));
        a["values"] = nlohmann::json::array();
    }
    // Base affixes (a Mutation's Corrosion Base) are kept by their text.
    nlohmann::json kept = nlohmann::json::array();
    for (const auto& a : craft["base_affixes"]) {
        const QString text = qs(a.value("text", ""));
        const nlohmann::json& list = rowsOf(now, craft.value("corrosion", "") == "mutation" ? "corrosion_base" : "base_affixes");
        // The same text first: two tiers of one affix differ only in their numbers.
        auto there = std::find(list.begin(), list.end(), a.value("text", ""));
        if (there == list.end())
            there = std::find_if(list.begin(), list.end(), [&](const auto& t) { return familyKey(qs(t.template get<std::string>())) == familyKey(text); });
        if (there == list.end()) {
            lost << RollEditor::resolve(text, a.value("values", std::vector<double>{}));
            continue;
        }
        const std::string found = there->get<std::string>();
        kept.push_back({{"text", found}, {"values", itemseason::movedRolls(text, a.value("values", std::vector<double>{}), qs(found))}});
    }
    craft["base_affixes"] = kept;
    const QString tower = towerRoll_->text(), towerWas = towerRoll_->resolved();
    loadCraft(craft);
    for (int s = 0; s < 6; ++s) {
        if (rolls[s].text.isEmpty()) continue;
        RollEditor* roll = rowAt(s).roll;
        if (rowAt(s).family->currentIndex() <= 0) lost << RollEditor::resolve(rolls[s].text, rolls[s].values);
        else roll->setText(roll->text(), itemseason::movedRolls(rolls[s].text, rolls[s].values, roll->text()));
    }
    if (!tower.isEmpty() && towerRoll_->text().isEmpty()) lost << towerWas;
    updateSummary();
    showLost(lost);
    return lost;
}

// What the new base has no room for, until the next change of base or an Undo.
void CraftDialog::showLost(const QStringList& lost) {
    if (!baseNote_) return;
    QStringList lines;
    for (QString l : lost) lines << lang::line(l.replace(" | ", "\n")).replace("\n", ", ");
    baseNote_->setText(tr("Left out, not on this gear type: %1").arg(lines.join("; ")));
    baseNote_->setStyleSheet("color: " + checkcolour::colour().name() + ";");
    baseNote_->setVisible(!lost.isEmpty());
}
