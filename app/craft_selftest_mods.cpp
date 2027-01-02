// The Crafter self-check, areas "mods" and "moremods" (craft_selftest.h).
// The crafting windows' DPS beside each mod (ModDps.h; owner, 2026-12-10): what a mod on the item or in a list shows
// against the DPS change after really taking it off or picking it, in a window of its own. The slowest checks, so in two
// areas: crafted gear, and everything else.
#include "craft_selftest.h"

#include "CraftBoard.h"
#include "CraftUndo.h"
#include "DpsStrip.h"
#include "Editors.h"
#include "FollowerEditor.h"
#include "HeroEditor.h"
#include "ModDps.h"
#include "PrismDialog.h"
#include "SlateEditor.h"

#include "tob/GameData.h"
#include "tob/Upgrades.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QElapsedTimer>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSlider>
#include <QTabBar>
#include <QThread>

#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <memory>
#include <set>
#include <string>

using Dps = std::function<double(const nlohmann::json&)>;

namespace {

void settle(const std::function<bool()>& pending) {
    QElapsedTimer t;
    t.start();
    do {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(2);
    } while (pending() && t.elapsed() < 60000);
}
void settle(const ModDps* dps) {
    settle([dps] { return dps->pending(); });
}

// How many of a window's values were checked, and the worst ones.
struct Tally {
    int checked = 0, wrong = 0, changed = 0;
    void add(const QString& what, const ModDpsValue& shown, double from, double to) {
        const double change = from > 0.0 ? to / from - 1.0 : 0.0;
        const bool same = shown.known && !shown.old && std::abs(shown.change - change) < 1e-7;
        ++checked;
        changed += std::abs(change) > 1e-6;
        wrong += !same;
        if (!same)
            std::printf("    %s: shows %s%s, is %+.4f%%\n", qPrintable(what), qPrintable(shown.percent()), shown.old ? " (old)" : "", change * 100.0);
    }
};

// The picker's tabs (the affix libraries, Sequences, ...).
QTabBar* tabsOf(CraftDialog& d) { return d.findChild<QTabBar*>(); }

// Every slot and more of each list (TOB_MODS_FULL, ~50 s more); else a sample.
bool full() { return qEnvironmentVariableIsSet("TOB_MODS_FULL"); }

struct GearCheck {
    const CraftData& data;
    GearEditor gear;
    nlohmann::json build;
    Tally tally;

    GearCheck(const CraftData& d, const Dps& dps, nlohmann::json b) : data(d), gear(d), build(std::move(b)) {
        gear.setDpsFunction(dps);
        gear.setBuild(&build);
    }
    nlohmann::json item(long long id) const {
        for (const auto& it : build["inventory"])
            if (it.value("id", 0LL) == id) return it;
        return {};
    }
    std::unique_ptr<CraftDialog> open(long long id) {
        const nlohmann::json it = item(id);
        auto d = std::make_unique<CraftDialog>(data, QString::fromStdString(it.value("slot", "")), it);
        gear.previewDps(*d, id, it);
        return d;
    }
    // The build's DPS with the item after `edit`, from the Crafter's DPS strip.
    double after(long long id, const std::function<void(CraftDialog&)>& edit) {
        auto d = open(id);
        edit(*d);
        settle([&] { return d->dpsShown().pending; });
        return d->dpsShown().now;
    }
    // Each board slot's mod, and some of the mods it can take in each tab.
    void board(long long id, int picksPerTab) {
        auto d = open(id);
        settle(d->modDps());
        const double now = after(id, [](CraftDialog&) {});
        for (int s = 0; s < 10; ++s) {
            if (d->slotText(s) != "Empty affix" && d->slotDps(s).known)
                tally.add(QString("item %1 slot %2 off").arg(id).arg(s), d->slotDps(s), after(id, [s](CraftDialog& e) {
                              e.selectSlot(s);
                              for (QPushButton* b : e.findChildren<QPushButton*>())
                                  if (b->text().startsWith("Remove this slot")) b->click();
                          }), now);
            d->selectSlot(s);
            const char* tab = s < 6 ? "Affix" : s == 6 ? "Sequence" : s == 7 ? "Talent" : "Base Affix";
            if (!tabsOf(*d)->tabText(0).contains(tab) || (s < 6 && s % 3 != 0 && !full())) continue;   // a slot it has not
            for (int t = 0; t < tabsOf(*d)->count(); ++t) {
                d->setPickerTab(t);
                settle(d->modDps());
                const QStringList rows = d->pickerLines();
                int done = 0;
                for (int k = 0; k < rows.size() && done < picksPerTab; k += std::max<int>(1, rows.size() / picksPerTab)) {
                    const ModDpsValue shown = d->pickDps(rows[k]);
                    if (!shown.known) continue;   // greyed
                    ++done;
                    tally.add(QString("item %1 slot %2 pick %3").arg(id).arg(s).arg(rows[k]), shown, now, after(id, [&](CraftDialog& e) {
                                  e.selectSlot(s);
                                  e.setPickerTab(t);
                                  e.pickLine(rows[k]);
                              }));
                }
            }
        }
    }
};

// A legendary's drop-down or list entry's value, as its column shows it.
ModDpsValue entryValue(const CraftDialog& d, const QString& ending) {
    for (const auto& [id, v] : d.modDps()->values())
        if (id.endsWith(ending)) return v;
    return {};
}

void checkCraftedGear(const CraftData& data, const Dps& dps, const nlohmann::json& mia, const nlohmann::json& grosa) {
    GearCheck g(data, dps, mia);
    g.board(12, full() ? 2 : 1);   // a wand: affixes, base affixes, its Sequence
    check(g.tally.wrong == 0 && g.tally.checked >= 10 && g.tally.changed >= 5,
          "each mod on a wand and in the Crafter's lists shows the DPS it changes (" + std::to_string(g.tally.checked) + " checked)");
    g.tally = {};
    g.board(17, 1);   // a Vorax ring, grafts and all
    check(g.tally.wrong == 0 && g.tally.checked >= 8, "so do a Vorax limb's (" + std::to_string(g.tally.checked) + " checked)");
    GearCheck belt(data, dps, grosa);
    belt.board(8, 1);   // a belt with a Blending
    check(belt.tally.wrong == 0 && belt.tally.checked >= 8, "and a belt's, its Blending included (" + std::to_string(belt.tally.checked) + " checked)");
}

// Legendaries: a line off, a random line's other option, another Mutation and Blending.
void checkLegendaries(const CraftData& data, const Dps& dps, const nlohmann::json& mia) {
    GearCheck g(data, dps, mia);
    Tally legend;
    for (const long long id : {15LL, 18LL, 19LL, 20LL}) {
        auto d = g.open(id);
        settle(d->modDps());
        const double now = g.after(id, [](CraftDialog&) {});
        const nlohmann::json sections = d->lineSections(), item = d->item();
        const QStringList lines = d->legendaryBoardLines();
        for (int i = 0; i < lines.size(); ++i) {
            if (!d->legendaryLineDps(i).known) continue;
            nlohmann::json copy = g.build;
            for (const char* key : {"items", "inventory"})
                for (auto& it : copy[key])
                    if (it.value("id", 0LL) == id) {
                        std::set<std::string> gone;
                        for (const QString& part : lines[i].split('\n')) gone.insert(part.toStdString());
                        nlohmann::json kept = nlohmann::json::array();
                        for (const auto& l : it["lines"])
                            if (!gone.contains(l.get<std::string>())) kept.push_back(l);
                        it["lines"] = kept;
                    }
            legend.add(QString("legendary %1 line %2").arg(id).arg(i), d->legendaryLineDps(i), dps(copy), now);
        }
        for (QListWidget* list : d->findChildren<QListWidget*>("legendaryChoiceList")) {
            const int other = list->currentRow() == 0 ? 1 : 0;
            if (other >= list->count() || !(list->item(other)->flags() & Qt::ItemIsEnabled)) continue;
            const int at = static_cast<int>(d->findChildren<QListWidget*>("legendaryChoiceList").indexOf(list));
            legend.add(list->item(other)->text(), entryValue(*d, " " + list->item(other)->text()), now, g.after(id, [&](CraftDialog& e) {
                           e.findChildren<QListWidget*>("legendaryChoiceList")[at]->setCurrentRow(other);
                       }));
        }
        // A belt's Blending Rituals, one of each tab.
        d->selectSlot(7);
        for (int tab = 0; tab < 3 && !d->pickerLines().isEmpty(); ++tab) {
            d->setPickerTab(tab);
            settle(d->modDps());
            const QStringList rows = d->pickerLines();
            const QString row = rows[rows.size() / 2];
            legend.add(row, d->pickDps(row), now, g.after(id, [&](CraftDialog& e) {
                           e.selectSlot(7);
                           e.setPickerTab(tab);
                           e.pickLine(row);
                       }));
        }
        // The drop-downs with values: the Mutation, the Aember Bases.
        const QList<QComboBox*> boxes = d->findChildren<QComboBox*>();
        for (int b = 0; b < boxes.size(); ++b) {
            if (!dynamic_cast<ModDpsDelegate*>(boxes[b]->view()->itemDelegate())) continue;
            for (const int k : {0, boxes[b]->count() / 2}) {
                if (k == boxes[b]->currentIndex()) continue;
                ModDpsValue shown;
                const QString ending = QString("%1 %2").arg(reinterpret_cast<quintptr>(boxes[b])).arg(boxes[b]->itemText(k));
                legend.add(boxes[b]->itemText(k), entryValue(*d, ending), now,
                           g.after(id, [&](CraftDialog& e) { e.findChildren<QComboBox*>()[b]->setCurrentIndex(k); }));
            }
        }
    }
    check(legend.wrong == 0 && legend.checked >= 12 && legend.changed >= 3,
          "and a legendary's lines, random lines, Mutation, Aember Bases and Blending (" + std::to_string(legend.checked) + " checked)");
}

// "Affix DPS %" (owner, 2026-12-10): unticked, as it starts, only the lists show values; ticked, the mods on the item too;
// and the tick is the same one in every window.
void checkOwnBox(const CraftData& data, const Dps& dps, const nlohmann::json& mia) {
    GearCheck g(data, dps, mia);
    auto d = g.open(12), other = g.open(12);
    d->selectSlot(0);
    settle(d->modDps());
    const auto lists = [&] {
        int known = 0;
        for (const QString& row : d->pickerLines()) known += d->pickDps(row).known;
        return known;
    };
    const auto onItem = [&] {
        int known = 0;
        for (int s = 0; s < 10; ++s) known += d->slotDps(s).known;
        return known;
    };
    QCheckBox* box = d->findChild<QCheckBox*>("modDpsOnItem");
    QCheckBox* second = other->findChild<QCheckBox*>("modDpsOnItem");
    if (!box || !second) {
        check(false, "the Crafter has a Affix DPS % check box");
        return;
    }
    const bool off = !box->isChecked() && onItem() == 0 && lists() > 3;
    if (qEnvironmentVariableIsSet("TOB_MODS_SHOT")) {
        d->resize(1280, 900);
        d->show();
        for (int k = 0; k < 5; ++k) QApplication::processEvents();
        d->grab().save(qEnvironmentVariable("TOB_MODS_SHOT") + "_gear_off.png");
    }
    box->click();
    settle(d->modDps());
    const bool on = onItem() > 4 && lists() > 3 && second->isChecked();
    box->click();
    settle(d->modDps());
    check(off && on && onItem() == 0 && lists() > 3 && !second->isChecked(),
          "Affix DPS %, off at first, shows the values of the mods on the item; the lists always have theirs");
}

// The values follow the item: a roll moved or an affix taken off in the same window, without it being saved.
void checkFollows(const CraftData& data, const Dps& dps, const nlohmann::json& mia) {
    GearCheck g(data, dps, mia);
    auto d = g.open(12);
    settle(d->modDps());
    int slot = -1;
    for (int s = 0; s < 6; ++s)
        if (slot < 0 && d->slotDps(s).known && d->slotDps(s).change > 1e-4 && !d->slotText(s).contains("Max Mana")) slot = s;
    if (slot < 0) {
        check(false, "a wand's affix raises the DPS");
        return;
    }
    d->selectSlot(slot);
    settle(d->modDps());
    const ModDpsValue full = d->slotDps(slot);
    d->setAffix(slot, 0);
    const bool dropped = [&] {
        settle(d->modDps());
        return !d->findChildren<BoardSlot*>().isEmpty() && d->slotText(slot) == "Empty affix" && !d->slotDps(slot).known;
    }();
    d->undoHistory()->undo();
    settle(d->modDps());
    const ModDpsValue back = d->slotDps(slot);
    d->selectSlot(slot);
    QSlider* slider = nullptr;
    for (RollEditor* r : d->findChildren<RollEditor*>())
        if (!slider && !r->text().isEmpty() && r->resolved().replace(" | ", "\n") == d->slotText(slot))
            for (QSlider* s : r->findChildren<QSlider*>())
                if (s->maximum() > 2) slider = s;
    bool moved = false;
    if (slider) {
        slider->setValue(slider->value() == 0 ? slider->maximum() : 0);
        settle(d->modDps());
        moved = d->slotDps(slot).known && !d->slotDps(slot).old && std::abs(d->slotDps(slot).change - full.change) > 1e-9;
    }
    check(dropped && back.known && std::abs(back.change - full.change) < 1e-9 && moved,
          "a mod's DPS follows the item as it is crafted: taken off, undone, its roll moved");
    // A shown value never waits: an edit right after another drops what was still to come.
    d->selectSlot((slot + 1) % 6);
    d->setPickerTab(1);
    QElapsedTimer t;
    t.start();
    for (int k = 0; k < 6; ++k) {
        d->setPickerTab(k % 3);
        QApplication::processEvents();
    }
    const qint64 took = t.elapsed();
    settle(d->modDps());
    std::printf("    6 lists opened in a row: %lld ms\n", static_cast<long long>(took));
    check(took < 3000 && !d->modDps()->pending(), "changing lists before their DPS is in holds nothing up");
    if (qEnvironmentVariableIsSet("TOB_MODS_SHOT")) {
        d->setPickerTab(0);
        d->resize(1280, 900);
        d->show();
        settle(d->modDps());
        for (int k = 0; k < 5; ++k) QApplication::processEvents();
        d->grab().save(qEnvironmentVariable("TOB_MODS_SHOT") + "_gear.png");
        auto legendary = g.open(15);
        legendary->resize(1280, 900);
        legendary->selectLegendaryLine(2);
        legendary->show();
        settle(legendary->modDps());
        legendary->grab().save(qEnvironmentVariable("TOB_MODS_SHOT") + "_legendary.png");
    }
}

void checkMemories(const tob::GameData& game, const CraftData& data, const Dps& dps, const nlohmann::json& mia) {
    Tally tally;
    const double now = dps(mia);
    const auto after = [&](int slot, const std::function<void(HeroEditor&)>& edit) {
        nlohmann::json copy = mia;
        HeroEditor other(game.traits, data.crafting);
        other.setBuild(&copy);
        other.enhancingDialog(slot);
        edit(other);
        return dps(copy);
    };
    for (int slot = 0; slot < 4; ++slot) {
        if (!full() && slot != 0 && slot != 3) continue;   // the revived one and the Special slot's
        nlohmann::json build = mia;
        HeroEditor page(game.traits, data.crafting);
        page.setDpsFunction(dps);
        page.setBuild(&build);
        QDialog* window = page.enhancingDialog(slot);
        window->show();
        settle(page.modDps());
        for (int row = 0; row < 4; ++row) {
            if (!full() && row % 2 == 1) continue;
            page.selectAffix(slot, row);
            settle(page.modDps());
            const QStringList texts = page.possibleAffixes(slot);
            if (texts.isEmpty()) continue;
            const auto family = [&](int k) { return k == 0 ? QString() : QString(texts[k]).replace("X", "#"); };
            if (page.affixDpsShown(slot, row).known)
                tally.add(QString("memory %1 row %2 off").arg(slot).arg(row), page.affixDpsShown(slot, row), after(slot, [&](HeroEditor& e) {
                              e.selectAffix(slot, row);
                              e.reconstruct(slot, {});
                          }), now);
            for (int k = 0; k < texts.size(); k += std::max<int>(1, texts.size() / (full() ? 3 : 1))) {
                if (!page.possibleDps(slot, family(k)).known) continue;
                tally.add(QString("memory %1 row %2 pick %3").arg(slot).arg(row).arg(texts[k]), page.possibleDps(slot, family(k)), now,
                          after(slot, [&](HeroEditor& e) {
                              e.selectAffix(slot, row);
                              e.reconstruct(slot, family(k));
                          }));
            }
        }
        if (slot < 3) {
            const QStringList keys = page.revivalKeys(slot);
            if (page.revivalDps(slot, {}).known)
                tally.add(QString("memory %1 revival off").arg(slot), page.revivalDps(slot, {}),
                          after(slot, [&](HeroEditor& e) { e.pickRevival(slot, {}); }), now);
            for (int k = 0; k < keys.size(); k += std::max<int>(1, keys.size() / (full() ? 5 : 3)))
                tally.add(QString("memory %1 revival %2").arg(slot).arg(keys[k]), page.revivalDps(slot, keys[k]), now,
                          after(slot, [&](HeroEditor& e) { e.pickRevival(slot, keys[k]); }));
        }
        page.selectAffix(slot, 2);
        settle(page.modDps());
        for (int k = 0; k < 5; ++k) QApplication::processEvents();
        if (slot == 0 && qEnvironmentVariableIsSet("TOB_MODS_SHOT"))
            window->grab().save(qEnvironmentVariable("TOB_MODS_SHOT") + "_memory.png");
        window->hide();
    }
    check(tally.wrong == 0 && tally.checked >= 10 && tally.changed >= 5,
          "each mod in Memory Enhancing shows the DPS it changes, Memory Revival included (" + std::to_string(tally.checked) + " checked)");
}

void checkSlates(const CraftData& data, const Dps& dps, const nlohmann::json& mia) {
    Tally tally;
    const double now = dps(mia);
    const auto after = [&](int slate, int node, const std::function<void(SlateEditor&)>& edit) {
        nlohmann::json copy = mia;
        SlateEditor other(data.slates);
        other.setBuild(&copy);
        other.selectSlateForTest(slate);
        other.openCrafter();
        other.craftSelectForTest(node);
        edit(other);
        return dps(copy);
    };
    for (const int slate : {0, 2, 4}) {   // a named one, the Nether King's, a god's
        nlohmann::json build = mia;
        SlateEditor editor(data.slates);
        editor.setDpsFunction(dps);
        editor.setBuild(&build);
        editor.selectSlateForTest(slate);
        editor.openCrafter();
        settle(editor.modDps());
        const bool netherKing = build["slates"][slate].value("kind", "") == "netherking";
        const QStringList nodes = editor.craftSlotsForTest();
        for (int n = 0; n < nodes.size(); ++n) {
            editor.craftSelectForTest(n);
            if (!full() && n % 2 == 1) continue;
            // Only until the few checked below are in.
            const QStringList listed = editor.craftOptionsForTest();
            settle([&] {
                bool in = editor.craftSlotDps(n).known || nodes[n].endsWith("|");
                for (int k = 0; k < std::min<int>(2, listed.size()); ++k)
                    in = in && (editor.craftOptionDps(listed[k]).known && !editor.craftOptionDps(listed[k]).old);
                return editor.modDps()->pending() && (full() || !in);
            });
            // A Nether King's Brand goes with those after it when removed: only the last is one mod.
            if (editor.craftSlotDps(n).known && !nodes[n].startsWith("Core") && (!netherKing || n < 2 || n == nodes.size() - 1))
                tally.add(QString("slate %1 node %2 off").arg(slate).arg(n), editor.craftSlotDps(n),
                          after(slate, n, [](SlateEditor& e) { e.craftRemoveForTest(); }), now);
            const QStringList options = editor.craftOptionsForTest();
            for (int k = 0; k < options.size(); k += full() ? std::max<int>(1, options.size() / 2) : options.size()) {
                if (!editor.craftOptionDps(options[k]).known || editor.craftOptionDps(options[k]).old) continue;
                tally.add(QString("slate %1 node %2 pick %3").arg(slate).arg(n).arg(options[k]), editor.craftOptionDps(options[k]), now,
                          after(slate, n, [&](SlateEditor& e) { e.craftPickForTest(options[k]); }));
            }
        }
        if (slate == 4 && qEnvironmentVariableIsSet("TOB_MODS_SHOT"))
            editor.crafterForTest()->grab().save(qEnvironmentVariable("TOB_MODS_SHOT") + "_slate.png");
        editor.crafterForTest()->hide();
    }
    check(tally.wrong == 0 && tally.checked >= 8 && tally.changed >= 3,
          "each talent in slate crafting shows the DPS it changes (" + std::to_string(tally.checked) + " checked)");
}

// "Sort by DPS%" in slate crafting: best first, as the rows lie, and the game's order again once off.
void checkSlateSort(const CraftData& data, const Dps& dps, const nlohmann::json& mia) {
    nlohmann::json build = mia;
    SlateEditor editor(data.slates);
    editor.setDpsFunction(dps);
    editor.setBuild(&build);
    editor.selectSlateForTest(4);
    editor.openCrafter();
    QPushButton* sort = editor.craftSortForTest();
    const QStringList before = editor.craftOptionsForTest();
    const auto inOrder = [&] {
        const QStringList rows = editor.craftRowsForTest();
        double last = std::numeric_limits<double>::infinity();
        bool ok = rows == editor.craftOptionsForTest(), valued = true;
        for (const QString& text : rows) {
            const ModDpsValue v = editor.craftOptionDps(text);
            if (!v.known) {
                valued = false;
                continue;
            }
            ok = ok && valued && !v.old && v.change <= last;   // those without a value come last
            last = v.change;
        }
        return ok && last < std::numeric_limits<double>::infinity();
    };
    check(sort && !sort->isHidden() && !sort->isChecked() && editor.craftRowsForTest() == before,
          "slate crafting lists its talents in the game's order until Sort by DPS% is on");
    if (!sort) return;
    sort->click();
    settle([&] { return editor.modDps()->pending() || !inOrder(); });
    const QStringList sorted = editor.craftOptionsForTest();
    check(inOrder() && sorted != before && sorted.size() == before.size() && editor.craftOptionDps(sorted.front()).change > 0,
          "Sort by DPS% puts the best talent first");
    if (qEnvironmentVariableIsSet("TOB_MODS_SHOT"))
        editor.crafterForTest()->grab().save(qEnvironmentVariable("TOB_MODS_SHOT") + "_slate_sort.png");
    editor.craftPickForTest(sorted[1]);
    editor.craftSelectForTest(1);
    settle([&] { return editor.modDps()->pending() || !inOrder(); });
    check(inOrder(), "the talents stay sorted for the next node and after a pick");
    editor.craftSelectForTest(0);
    sort->click();
    check(!sort->isChecked() && editor.craftRowsForTest() == before, "with Sort by DPS% off the talents are in the game's order again");
    editor.crafterForTest()->hide();
    // A named slate's list is cut at 400 in the game's order, never when sorted.
    int longest = 0;
    bool whole = true;
    for (int slate = 0; slate < static_cast<int>(build["slates"].size()); ++slate) {
        if (build["slates"][slate].value("kind", "") != "legendary") continue;
        editor.selectSlateForTest(slate);
        editor.openCrafter();
        for (const bool on : {false, true}) {
            if (sort->isChecked() != on) sort->click();
            const int all = editor.craftOptionCountsForTest()["all"], listed = static_cast<int>(editor.craftOptionsForTest().size());
            longest = std::max(longest, all);
            whole = whole && listed == (on ? all : std::min(all, 400));
        }
        sort->click();
        editor.crafterForTest()->hide();
    }
    check(whole && longest > 400, "sorting by DPS% covers a named slate's whole list (" + std::to_string(longest) + " talents)");
}

void checkPrism(const CraftData& data, const Dps& dps, const nlohmann::json& mia) {
    int page = -1;
    for (int r = 0; r < static_cast<int>(mia["talents"].size()); ++r)
        if (mia["talents"][r].contains("prism")) page = r;
    if (page < 0) {
        check(false, "Mia's build has a prism");
        return;
    }
    const auto with = [&](const nlohmann::json& prism) {
        nlohmann::json copy = mia;
        const nlohmann::json slot = copy["talents"][page]["prism"].value("slot", nlohmann::json());
        copy["talents"][page]["prism"] = prism;
        if (!slot.is_null()) copy["talents"][page]["prism"]["slot"] = slot;
        return copy;
    };
    const nlohmann::json worn = mia["talents"][page]["prism"];
    PrismDialog dialog(data.prisms, worn);
    dialog.setDps({with, dps});
    settle(dialog.modDps());
    const double now = dps(with(dialog.prism()));
    Tally tally;
    const QList<QComboBox*> boxes = dialog.findChildren<QComboBox*>();   // rarity, base, area, slot 2, slot 3
    const char* ids[] = {"", "base", "area", "slot2", "slot3"};
    for (int b = 1; b < 5 && b < boxes.size(); ++b) {
        const auto after = [&](int k) {
            PrismDialog other(data.prisms, worn);
            other.findChildren<QComboBox*>()[b]->setCurrentIndex(k);
            return dps(with(other.prism()));
        };
        if (dialog.shownDps(ids[b]).known) tally.add(QString("prism %1 off").arg(ids[b]), dialog.shownDps(ids[b]), after(0), now);
        for (int k = 0; k < boxes[b]->count(); k += std::max(1, boxes[b]->count() / 4)) {
            const ModDpsValue shown = dialog.shownDps(QString("%1 %2").arg(ids[b], boxes[b]->itemText(k)));
            if (shown.known) tally.add(QString("prism %1 %2").arg(ids[b], boxes[b]->itemText(k)), shown, now, after(k));
        }
    }
    check(tally.wrong == 0 && tally.checked >= 10 && tally.changed >= 1,
          "each affix of an Ethereal Prism shows the DPS it changes (" + std::to_string(tally.checked) + " checked)");
    if (qEnvironmentVariableIsSet("TOB_MODS_SHOT")) {
        dialog.show();
        QApplication::processEvents();
        dialog.grab().save(qEnvironmentVariable("TOB_MODS_SHOT") + "_prism.png");
    }
}

void checkFollower(const tob::GameData& game, const CraftData& data, const Dps& dps, const nlohmann::json& mia) {
    nlohmann::json build = mia;
    FollowerEditor page(data.followers, game.skills);
    page.setDpsFunction(dps);
    page.setBuild(&build);
    page.resize(1300, 900);
    page.show();
    const double now = dps(build);
    Tally tally;
    for (int slot = 0; slot < 3; ++slot) {
        page.openSlot(slot);
        settle(page.modDps());
        const auto values = page.modDps()->values();
        for (int which = 0; which < 3; ++which) {
            const auto after = [&](const QString& mod) {
                nlohmann::json copy = mia;
                FollowerEditor other(data.followers, game.skills);
                other.setBuild(&copy);
                other.resize(1300, 900);
                other.show();
                other.openSlot(slot);
                other.pickMod(which, mod);
                return dps(copy);
            };
            if (page.tabDpsShown(which).known)
                tally.add(QString("follower %1 mod %2 off").arg(slot).arg(which), page.tabDpsShown(which), after({}), now);
            const QString head = QString("slot %1 pick %2 ").arg(slot).arg(which);
            int seen = 0;
            for (const auto& [id, v] : values)
                if (id.startsWith(head) && ++seen <= 4) tally.add(id, v, now, after(id.mid(head.size())));
        }
    }
    check(tally.wrong == 0 && tally.checked >= 10,
          "each support of a follower's skill shows the DPS it changes (" + std::to_string(tally.checked) + " checked, " +
              std::to_string(tally.changed) + " change it)");
    page.openSlot(1);
    settle(page.modDps());
    if (qEnvironmentVariableIsSet("TOB_MODS_SHOT")) page.grab().save(qEnvironmentVariable("TOB_MODS_SHOT") + "_follower.png");
}

} // namespace

void selftestMods(const Selftest& self) {
    const Dps dps = [&self](const nlohmann::json& b) { return tob::buildDps(self.game, b); };
    ModDps::setOwnShown(true);
    checkCraftedGear(self.data, dps, readJson(self.dataDir / "builds" / "Mia_Sage_2.json"),
                     readJson(self.dataDir / "builds" / "Corrosive Throw Grosa2 No Supports.json"));
    ModDps::setOwnShown(false);
}

void selftestMoreMods(const Selftest& self) {
    const Dps dps = [&self](const nlohmann::json& b) { return tob::buildDps(self.game, b); };
    const nlohmann::json mia = readJson(self.dataDir / "builds" / "Mia_Sage_2.json");
    checkOwnBox(self.data, dps, mia);
    ModDps::setOwnShown(true);   // the rest reads the values on the item too
    checkLegendaries(self.data, dps, mia);
    checkFollows(self.data, dps, mia);
    checkMemories(self.game, self.data, dps, mia);
    checkSlates(self.data, dps, mia);
    checkSlateSort(self.data, dps, mia);
    checkPrism(self.data, dps, mia);
    checkFollower(self.game, self.data, dps, mia);
    ModDps::setOwnShown(false);
}
