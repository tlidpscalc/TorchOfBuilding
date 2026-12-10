// Memory Enhancing's DPS beside each mod (owner, 2026-12-10; ModDps.h): the memory's base stat, affixes and revival,
// and the lists they are picked from. Each value is the build's DPS as it is against the same with the slot's memory
// changed by that one mod (withMemory), so what hangs on it, such as a trait level or the Special slot, is in it.
#include "HeroEditor.h"
#include "ModDps.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDialog>
#include <QListWidget>

namespace {

const QColor kCardGround("#302d28");   // the Enhancing card's rows
} // namespace

ModDpsLabel* HeroEditor::affixDps(int i, int row) {
    auto* label = new ModDpsLabel;
    label->setGround(kCardGround);
    if (modDps_ && modDps_->active() && ModDps::ownShown()) label->setValue(modDps_->last(QString("memory %1 row %2").arg(i).arg(row)));
    affixDps_[i][row] = label;
    return label;
}

ModDpsPass HeroEditor::modDpsPass() {
    ModDpsPass pass;
    if (!build_) return pass;
    for (int i = 0; i < 4; ++i) {
        if (!enhancing_[i] || !enhancing_[i]->isVisible() || i >= static_cast<int>((*build_)["hero_memories"].size())) continue;
        if (pass.key.empty()) {
            pass.key = std::to_string(std::hash<std::string>{}(build_->dump()));
            pass.build = [this] { return *build_; };
        }
        if (memory(i).contains("memory")) memoryAsks(i, pass);
        if (i < 3) revivalAsks(i, pass);
    }
    return pass;
}

ModDpsAsk HeroEditor::memoryAsk(int i, const QString& id, const nlohmann::json& entry, bool own, const std::string& context) {
    ModDpsAsk ask;
    ask.id = id;
    ask.own = own;
    ask.key = context + "|" + std::to_string(i) + "|" + entry.dump();
    ask.build = [this, i, entry] { return withMemory(i, entry); };
    return ask;
}

void HeroEditor::memoryAsks(int i, ModDpsPass& pass) {
    MemoryPanel& p = panels_[i];
    const nlohmann::json entry = memory(i);
    const std::string now = pass.key;
    AffixRow* rows[] = {&p.fixed[0], &p.fixed[1], &p.random[0], &p.random[1]};
    // Where row r's affix is in the saved list, which skips empty rows; and how many it holds before.
    const auto saved = [&](int r) { return r % 2 == 1 && rows[r - 1]->family->currentData().toString().isEmpty() ? 0 : r % 2; };
    const auto listOf = [](int r) { return r < 2 ? "fixed" : "random"; };
    const auto own = [&](int r, const nlohmann::json& without) {
        if (!affixDps_[i][r]) return;
        ModDpsAsk ask = memoryAsk(i, QString("memory %1 row %2").arg(i).arg(r), without, true, now);
        ask.show = [label = affixDps_[i][r]](const ModDpsValue& v) {
            if (label) label->setValue(v);
        };
        ask.onScreen = ModDps::onScreen(affixDps_[i][r]);
        pass.asks.push_back(std::move(ask));
    };
    nlohmann::json noBase = entry;
    noBase["memory"]["base"] = -1;
    own(4, noBase);
    for (int r = 0; r < 4; ++r) {
        const nlohmann::json list = entry["memory"].value(listOf(r), nlohmann::json::array());
        if (rows[r]->roll->text().isEmpty() || saved(r) >= static_cast<int>(list.size())) continue;
        nlohmann::json without = entry;
        without["memory"][listOf(r)].erase(static_cast<std::size_t>(saved(r)));
        own(r, without);
    }

    // What the selected affix can become.
    const int r = affixRow_[i];
    const QString current = rows[r]->family->currentData().toString();
    ModDpsDelegate* column = ModDpsDelegate::on(possible_[i]);
    for (int k = 0; k < possible_[i]->count(); ++k) {
        const QString family = possible_[i]->item(k)->data(Qt::UserRole).toString();
        const QString text = possible_[i]->item(k)->text();
        nlohmann::json picked = entry;
        nlohmann::json& list = picked["memory"][listOf(r)];
        if (!list.is_array()) list = nlohmann::json::array();
        const std::size_t at = static_cast<std::size_t>(saved(r));
        const bool held = !current.isEmpty() && at < list.size();
        if (family != current) {
            if (family.isEmpty()) {
                if (held) list.erase(at);
            } else {
                const nlohmann::json row = affixEntry(i, r < 2, family, rows[r]->tier->currentData().toString());
                if (row.is_null()) continue;
                if (held) list[at] = row;
                else list.insert(list.begin() + static_cast<std::ptrdiff_t>(std::min(at, list.size())), row);
            }
        }
        ModDpsAsk ask = memoryAsk(i, QString("memory %1 pick %2 %3").arg(i).arg(r).arg(text), picked, false, now);
        if (family == current) ask.key = now;
        ask.show = [column = QPointer<ModDpsDelegate>(column), text](const ModDpsValue& v) {
            if (column) column->set(text, v);
        };
        ask.onScreen = [list = QPointer<QListWidget>(possible_[i]), k] {
            return list && list->item(k) && list->isVisible() && list->viewport()->rect().intersects(list->visualItemRect(list->item(k)));
        };
        pass.asks.push_back(std::move(ask));
    }

    ModDpsDelegate* stats = ModDpsDelegate::on(p.baseStat);
    for (int k = 0; k < p.baseStat->count(); ++k) {
        nlohmann::json picked = entry;
        picked["memory"]["base"] = k;
        const QString text = p.baseStat->itemText(k);
        ModDpsAsk ask = memoryAsk(i, QString("memory %1 base %2").arg(i).arg(text), picked, false, now);
        if (k == p.baseStat->currentIndex()) ask.key = now;
        ask.show = [stats = QPointer<ModDpsDelegate>(stats), text](const ModDpsValue& v) {
            if (stats) stats->set(text, v);
        };
        ask.onScreen = ModDps::onScreen(p.baseStat->view()->viewport());
        pass.asks.push_back(std::move(ask));
    }
}

// Memory Revival: its line, the affixes and the tiers of the one it has.
void HeroEditor::revivalAsks(int i, ModDpsPass& pass) {
    MemoryPanel& p = panels_[i];
    const nlohmann::json entry = memory(i);
    const std::string now = pass.key;
    nlohmann::json none = entry;
    none.erase("revival");
    if (entry.contains("revival")) {
        ModDpsAsk ask = memoryAsk(i, QString("memory %1 revival").arg(i), none, true, now);
        ask.show = [roll = QPointer<RollEditor>(p.revivalRoll)](const ModDpsValue& v) {
            if (roll) roll->setDps(v);
        };
        ask.onScreen = ModDps::onScreen(p.revivalRoll);
        pass.asks.push_back(std::move(ask));
    }
    const auto add = [&](QComboBox* box, int k, const QString& text, const char* what) {
        nlohmann::json picked = none;
        if (!text.isEmpty()) picked["revival"] = {{"text", text.toStdString()}, {"values", nlohmann::json::array()}};
        const QString label = box->itemText(k);
        ModDpsAsk ask = memoryAsk(i, QString("memory %1 %2 %3").arg(i).arg(what, label), picked, false, now);
        if (k == box->currentIndex()) ask.key = now;
        ModDpsDelegate* column = ModDpsDelegate::on(box);
        ask.show = [column = QPointer<ModDpsDelegate>(column), label](const ModDpsValue& v) {
            if (column) column->set(label, v);
        };
        ask.onScreen = ModDps::onScreen(box->view()->viewport());
        pass.asks.push_back(std::move(ask));
    };
    const std::vector<RevivalFamily> families = revivalFamilies();
    for (int k = 0; k < p.revival->count(); ++k) {
        const QString key = p.revival->itemData(k).toString();
        if (k == 0) add(p.revival, k, {}, "revive");
        for (const RevivalFamily& f : families)
            if (!key.isEmpty() && f.key == key) add(p.revival, k, f.tiers.front(), "revive");
    }
    for (int k = 0; k < p.revivalTier->count(); ++k) add(p.revivalTier, k, p.revivalTier->itemData(k).toString(), "revival tier");
}

ModDpsValue HeroEditor::affixDpsShown(int slot, int row) const { return modDps_->last(QString("memory %1 row %2").arg(slot).arg(row)); }

ModDpsValue HeroEditor::possibleDps(int slot, const QString& family) const {
    for (int k = 0; k < possible_[slot]->count(); ++k)
        if (possible_[slot]->item(k)->data(Qt::UserRole).toString() == family)
            return modDps_->last(QString("memory %1 pick %2 %3").arg(slot).arg(affixRow_[slot]).arg(possible_[slot]->item(k)->text()));
    return {};
}

ModDpsValue HeroEditor::revivalDps(int slot, const QString& family) const {
    if (family.isEmpty()) return modDps_->last(QString("memory %1 revival").arg(slot));
    const int k = panels_[slot].revival->findData(family);
    return k < 0 ? ModDpsValue{} : modDps_->last(QString("memory %1 revive %2").arg(slot).arg(panels_[slot].revival->itemText(k)));
}

QStringList HeroEditor::revivalKeys(int slot) const {
    QStringList out;
    for (const RevivalFamily& f : revivalFamilies())
        if (panels_[slot].revival->findData(f.key) >= 0) out << f.key;
    return out;
}

void HeroEditor::pickRevival(int slot, const QString& family) {
    panels_[slot].revival->setCurrentIndex(std::max(0, panels_[slot].revival->findData(family)));
}
