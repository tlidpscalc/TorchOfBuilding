// The Crafter's DPS beside each mod (owner, 2026-12-10; ModDps.h): the slots and lines of the item, and every list a mod
// is picked from. Each value is the build's DPS with the item as it stands, worn in its slot (the DPS strip's build),
// against the same with one mod taken off or put on; the variant is made from the item's lines, as the Crafter writes
// them (item()), not by crafting it.
#include "CraftDialog.h"
#include "CraftBoard.h"
#include "ModDps.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QListWidget>
#include <QStandardItemModel>

#include <algorithm>

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }
std::string ss(const QString& s) { return s.toStdString(); }

int rankOf(const std::string& tier) { return tier == "0+" ? -1 : std::atoi(tier.c_str()); }

std::function<bool()> itemOnScreen(QListWidget* list, int row) {
    return [list = QPointer<QListWidget>(list), row] {
        return list && list->item(row) && list->isVisible() &&
               list->viewport()->rect().intersects(list->visualItemRect(list->item(row)));
    };
}

// The graft's entry of the craft block as craftJson writes it, or its removal (the engine reads a graft's legendary and
// lines there: it goes inactive while that legendary is worn).
void putGraft(nlohmann::json& craft, int at, const nlohmann::json& line, const QString& legendary) {
    nlohmann::json lines = craft.value("organ", nlohmann::json::object()).value("lines", nlohmann::json::array());
    if (at >= 0 && at < static_cast<int>(lines.size())) {
        if (line.is_null()) lines.erase(static_cast<std::size_t>(at));
        else lines[static_cast<std::size_t>(at)] = line;
    } else if (!line.is_null()) {
        lines.push_back(line);
    }
    if (!legendary.isEmpty()) craft["organ"]["legendary"] = ss(legendary);
    if (craft.contains("organ")) craft["organ"]["lines"] = lines;
}

} // namespace

struct CraftDialog::ItemNow {
    nlohmann::json item;
    std::vector<ModPlace> places;   // of each of its lines
    std::string key;
};

void CraftDialog::refreshModDps() {
    if (modDps_) modDps_->refresh();
}

// The line section and place of what board slot `slot` holds (place -1: nothing).
CraftDialog::ModPlace CraftDialog::placeOf(int slot) const {
    if (slot == 6) return {"tower", towerRoll_->text().isEmpty() ? -1 : 0};
    if (slot == 7) return {"blending", blendingRoll_->text().isEmpty() ? -1 : 0};
    if (slot >= 8) return {"base_affix", slot - 8 < static_cast<int>(baseAffixes_.size()) ? slot - 8 : -1};
    if (const int g = graftAt(slot); g >= 0) return {"graft", g == 1 && !organRoll_[0]->text().isEmpty() ? 1 : 0};
    const int side = slot < 3 ? 0 : 3;
    int at = 0;
    for (int s = side; s < slot; ++s) at += rowAt(s).family->currentIndex() > 0;
    return {slot < 3 ? "prefix" : "suffix", rowAt(slot).family->currentIndex() > 0 ? at : -1};
}

// The mod picking an affix in the list gives: its tier's line, better by the slot's corrosion upgrade (setAffix,
// updateRoll). The one the slot has at its roll.
CraftDialog::ModPick CraftDialog::affixPick(int slot, long long family, const std::string& tier) const {
    ModPick pick;
    pick.there = placeOf(slot);
    pick.section = slot < 3 ? "prefix" : "suffix";
    const nlohmann::json* t = typeData();
    if (!t) return pick;
    std::vector<const nlohmann::json*> rows;
    for (const auto& r : (*t)[slot < 3 ? "prefixes" : "suffixes"])
        if (r.value("family", 0LL) == family) rows.push_back(&r);
    std::sort(rows.begin(), rows.end(),
              [](const auto* a, const auto* b) { return rankOf(a->value("tier", "")) < rankOf(b->value("tier", "")); });
    const int ilvl = ilvl_->currentData().toInt();
    const auto craftable = [&](const nlohmann::json* r) { return r->value("level", 0) <= ilvl && r->value("tier", "") != "0+"; };
    auto it = std::find_if(rows.begin(), rows.end(), [&](const auto* r) { return craftable(r) && r->value("tier", "") == tier; });
    if (it == rows.end())   // the best the item can craft (T1 at most)
        it = std::find_if(rows.begin(), rows.end(), [&](const auto* r) { return craftable(r) && rankOf(r->value("tier", "")) >= 1; });
    if (it == rows.end()) return pick;
    const AffixRow& row = rowAt(slot);
    for (int s = row.family->currentIndex() > 0 ? row.upgrade->currentIndex() : 0; s > 0 && it != rows.begin(); --s) --it;
    pick.text = qs((*it)->value("text", ""));
    if (pick.text == row.roll->text()) pick.values = row.roll->values();
    return pick;
}

// The mod grafting `line` of `legendary` on the slot gives (graftLine, organText).
CraftDialog::ModPick CraftDialog::graftPick(int slot, const QString& legendary, const nlohmann::json& line) const {
    ModPick pick;
    pick.there = placeOf(slot);
    pick.section = "graft";
    pick.organ = legendary;
    pick.organText = pick.text = qs(line.value("text", ""));
    int g = graftAt(slot);
    for (int i = 0; g < 0 && i < 2; ++i)
        if (organRoll_[i]->text().isEmpty()) g = i;
    if (g >= 0 && organCorroded_[g]->isChecked() && line.contains("corroded")) pick.text = qs(line["corroded"].get<std::string>());
    if (g >= 0 && pick.text == organRoll_[g]->text()) pick.values = organRoll_[g]->values();
    return pick;
}

// A random line's text with option `option` rolled, corroded as the line is now (addLegendaryChoice).
QString CraftDialog::choiceText(const ChoiceRow& c, int option) const {
    const nlohmann::json* l = legendaryData(ss(legendary_->itemText(legendary_->currentIndex())));
    if (!l || option < 0) return {};
    const nlohmann::json variants = l->value("variants", nlohmann::json::object());
    const nlohmann::json options = variants.value(c.group, nlohmann::json::array());
    const nlohmann::json corroded = variants.value(c.group + " Corroded", nlohmann::json::array());
    const std::size_t i = static_cast<std::size_t>(option);
    if (i >= options.size()) return {};
    if (c.corroded->isChecked() && corroded.size() == 2 * options.size())
        return qs(corroded[2 * i].get<std::string>()) + " | " + qs(corroded[2 * i + 1].get<std::string>());
    if (c.corroded->isChecked() && i < corroded.size()) return qs(corroded[i].get<std::string>());
    return qs(options[i].get<std::string>());
}

// The item with the pick's mod in place of what it replaces.
nlohmann::json CraftDialog::itemWith(const ItemNow& now, const ModPick& pick) const {
    nlohmann::json out = now.item;
    const QString resolved = RollEditor::resolve(pick.text, pick.values);
    nlohmann::json added = nlohmann::json::array();
    for (const QString& part : resolved.split(" | "))
        if (!part.trimmed().isEmpty()) added.push_back(ss(part.trimmed()));
    nlohmann::json lines = nlohmann::json::array();
    bool placed = false;
    const auto put = [&] {
        for (const auto& l : added) lines.push_back(l);
        placed = true;
    };
    for (std::size_t i = 0; i < now.places.size(); ++i) {
        if (pick.there.at >= 0 && now.places[i] == pick.there) {
            if (!placed) put();
            continue;
        }
        lines.push_back(now.item["lines"][i]);
    }
    if (!placed) put();
    out["lines"] = lines;
    // What the engine reads in the craft block.
    nlohmann::json& craft = out["craft"];
    if (pick.section == "blending") {
        if (pick.text.isEmpty()) craft.erase("blending");
        else craft["blending"] = {{"text", ss(pick.text)}};
    }
    if (pick.there.section == "graft" || pick.section == "graft") {
        nlohmann::json line;
        if (pick.section == "graft" && !pick.text.isEmpty()) line = {{"text", ss(pick.organText)}, {"resolved", added}};
        putGraft(craft, pick.there.section == "graft" ? pick.there.at : -1, line, pick.organ);
    }
    if (pick.text.isEmpty() && craft.contains("legendary"))   // a removed line is no Corrosion Affix either
        if (const char* list = pick.there.section == "legendary" ? "lines" : pick.there.section == "choice" ? "choices" : nullptr;
            list && pick.there.at >= 0 && pick.there.at < static_cast<int>(craft["legendary"].value(list, nlohmann::json::array()).size()))
            craft["legendary"][list][static_cast<std::size_t>(pick.there.at)]["corroded"] = false;
    return out;
}

ModDpsAsk CraftDialog::askFor(const std::shared_ptr<const ItemNow>& now, const QString& id, const ModPick& pick, bool own) const {
    ModDpsAsk ask;
    ask.id = id;
    ask.own = own;
    if (pick.same) {
        ask.key = now->key;
        ask.build = [this, now] { return dpsPreview_.with(now->item); };
        return ask;
    }
    nlohmann::json item = itemWith(*now, pick);
    ask.key = item.dump();
    ask.build = [this, item = std::make_shared<const nlohmann::json>(std::move(item))] { return dpsPreview_.with(*item); };
    return ask;
}

ModDpsPass CraftDialog::modDpsPass() {
    ModDpsPass pass;
    if (!dpsPreview_.with) return pass;
    auto now = std::make_shared<ItemNow>();
    now->item = item();
    for (const auto& [line, source] : resolvedParts()) now->places.push_back({source.first, source.second});
    now->key = now->item.dump();
    pass.key = now->key;
    pass.build = [this, now] { return dpsPreview_.with(now->item); };
    if (kind_->currentIndex() == 2) {
        legendaryAsks(now, pass);
    } else {
        slotAsks(now, pass);
        pickAsks(now, pass);
    }
    return pass;
}

void CraftDialog::slotAsks(const std::shared_ptr<const ItemNow>& now, ModDpsPass& pass) {
    for (int s = 0; s < 10; ++s) {
        const ModPlace place = placeOf(s);
        if (place.at < 0 || !slotButtons_[s]->isVisibleTo(this)) {
            slotButtons_[s]->clearDps();
            continue;
        }
        ModDpsAsk ask = askFor(now, QString("slot %1").arg(s), ModPick{nullptr, place, place.section}, true);
        ask.show = [tile = slotButtons_[s]](const ModDpsValue& v) { tile->setDps(v); };
        ask.onScreen = ModDps::onScreen(slotButtons_[s]);
        pass.asks.push_back(std::move(ask));
    }
}

void CraftDialog::pickAsks(const std::shared_ptr<const ItemNow>& now, ModDpsPass& pass) {
    for (const ModPick& pick : picks_) {
        ModDpsAsk ask = askFor(now, QString("pick %1 %2").arg(boardSlot_).arg(pick.row->text()), pick, false);
        ask.show = [row = QPointer<PickRow>(pick.row)](const ModDpsValue& v) {
            if (row) row->setDps(v);
        };
        ask.onScreen = ModDps::onScreen(pick.row);
        pass.asks.push_back(std::move(ask));
    }
}

// A legendary's lines, each random line's options, and its Mutation, Aember Base and Blending boxes.
void CraftDialog::legendaryAsks(const std::shared_ptr<const ItemNow>& now, ModDpsPass& pass) {
    for (std::size_t i = 0; i < legendaryHolders_.size(); ++i) {
        ModPlace place;
        for (std::size_t k = 0; k < legendaryImplicit_.size(); ++k)
            if (legendaryImplicit_[k] == legendaryHolders_[i] && !aemberDropsImplicit()) place = {"implicit", static_cast<int>(k)};
        for (std::size_t k = 0; k < legendaryRolls_.size(); ++k)
            if (legendaryRolls_[k]->parentWidget() == legendaryHolders_[i]) place = {"legendary", static_cast<int>(k)};
        for (std::size_t k = 0; k < legendaryChoices_.size(); ++k)
            if (legendaryChoices_[k].roll->parentWidget() == legendaryHolders_[i]) place = {"choice", static_cast<int>(k)};
        if (place.at < 0) continue;
        ModDpsAsk ask = askFor(now, QString("line %1").arg(i), ModPick{nullptr, place, place.section}, true);
        ask.show = [tile = QPointer<BoardSlot>(legendaryButtons_[i])](const ModDpsValue& v) {
            if (tile) tile->setDps(v);
        };
        ask.onScreen = ModDps::onScreen(legendaryButtons_[i]);
        pass.asks.push_back(std::move(ask));
    }
    for (std::size_t k = 0; k < legendaryChoices_.size(); ++k) {
        const ChoiceRow& c = legendaryChoices_[k];
        ModDpsDelegate* column = ModDpsDelegate::on(c.list);
        for (int o = 0; o < c.list->count(); ++o) {
            if (!(c.list->item(o)->flags() & Qt::ItemIsEnabled)) continue;
            ModPick pick{nullptr, {"choice", static_cast<int>(k)}, "choice", choiceText(c, o)};
            pick.same = o == c.pick->currentIndex();
            const QString text = c.list->item(o)->text();
            ModDpsAsk ask = askFor(now, QString("choice %1 %2").arg(k).arg(text), pick, false);
            ask.show = [column = QPointer<ModDpsDelegate>(column), text](const ModDpsValue& v) {
                if (column) column->set(text, v);
            };
            ask.onScreen = itemOnScreen(c.list, o);
            pass.asks.push_back(std::move(ask));
        }
    }
    const QString corrosion = corrosion_->currentData().toString();
    if (corrosion == "mutation")
        boxAsks(now, pass, legendaryMutation_, legendaryMutationRoll_, {"mutation", legendaryMutationRoll_->text().isEmpty() ? -1 : 0});
    if (corrosion == "aember") {
        int at = 0;   // the filled ones, in order
        for (std::size_t i = 0; i < aemberPick_.size(); ++i)
            boxAsks(now, pass, aemberPick_[i], aemberRoll_[i], {"aember", aemberRoll_[i]->text().isEmpty() ? -1 : at++});
    }
    if (blending_->count() > 1) boxAsks(now, pass, blending_, blendingRoll_, placeOf(7));
}

// A drop-down of mods (its first entry takes the mod off) and the roll of the one it holds.
void CraftDialog::boxAsks(const std::shared_ptr<const ItemNow>& now, ModDpsPass& pass, QComboBox* box, RollEditor* roll,
                          const ModPlace& there) {
    const QString name = QString("%1 %2").arg(qs(there.section)).arg(reinterpret_cast<quintptr>(box));
    if (there.at >= 0) {
        ModDpsAsk ask = askFor(now, name, ModPick{nullptr, there, there.section}, true);
        ask.show = [roll = QPointer<RollEditor>(roll)](const ModDpsValue& v) {
            if (roll) roll->setDps(v);
        };
        ask.onScreen = ModDps::onScreen(roll);
        pass.asks.push_back(std::move(ask));
    }
    ModDpsDelegate* column = ModDpsDelegate::on(box);
    for (int k = 0; k < box->count(); ++k) {
        ModPick pick{nullptr, there, there.section, box->itemData(k).toString()};
        pick.same = k == box->currentIndex();
        const QString text = box->itemText(k);
        ModDpsAsk ask = askFor(now, name + " " + text, pick, false);
        ask.show = [column = QPointer<ModDpsDelegate>(column), text](const ModDpsValue& v) {
            if (column) column->set(text, v);
        };
        ask.onScreen = ModDps::onScreen(box->view()->viewport());
        pass.asks.push_back(std::move(ask));
    }
}

ModDpsValue CraftDialog::slotDps(int slot) const { return slotButtons_[slot]->dps(); }

ModDpsValue CraftDialog::pickDps(const QString& start) const {
    for (const ModPick& pick : picks_)
        if (pick.row->text().startsWith(start)) return pick.row->dps();
    return {};
}

ModDpsValue CraftDialog::legendaryLineDps(int index) const {
    return index >= 0 && index < static_cast<int>(legendaryButtons_.size()) ? legendaryButtons_[index]->dps() : ModDpsValue{};
}
