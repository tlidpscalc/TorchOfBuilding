// The window check's language run, third part (TOB_UITEST_LANGUAGE=results): the Summary tab and the results beside the build.
#include "window_check_language.h"

#include "EngineWords.h"
#include "Lang.h"
#include "MainWindow.h"
#include "NetherrealmPage.h"
#include "NetherrealmPanel.h"
#include "VoidChartWindow.h"
#include "NotesPage.h"
#include "SummaryPage.h"
#include "DummyPage.h"
#include "Editors.h"
#include "FollowerEditor.h"
#include "GearView.h"
#include "HeroEditor.h"
#include "PactEditor.h"
#include "SkillCard.h"
#include "SlateEditor.h"
#include "TalentEditor.h"
#include "UpgradeCard.h"
#include "UpgradesPage.h"

#include "tob/Netherrealm.h"

#include <nlohmann/json.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QEnterEvent>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QTabWidget>
#include <QTextEdit>
#include <QScrollBar>
#include <QSpinBox>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

#include <algorithm>
#include <set>

namespace {

using namespace langcheck;

// Brings the results tab holding `page` to the front.
void showResult(MainWindow& w, const QWidget* page) {
    auto* results = w.findChild<QTabWidget*>("resultTabs");
    for (int i = 0; results && i < results->count(); ++i)
        if (results->widget(i) == page || results->widget(i)->isAncestorOf(page)) results->setCurrentIndex(i);
    QApplication::processEvents();
}

void save(QWidget& widget, const QString& shots, const QString& name) {
    QApplication::processEvents();
    if (!shots.isEmpty()) widget.grab().save(QDir(shots).filePath(name + ".png"));
}

// The Summary with every section, its pictures' cards, one with nothing chosen; the player's layout as it was.
void checkSummary(MainWindow& w, const Check& check, QStringList& lines, const QString& shots) {
    showTab(w, "summary");
    auto* page = w.findChild<SummaryPage*>("summaryPage");
    check(page != nullptr, "the Summary tab is there");
    if (!page) return;
    page->showAllSections();
    windowcheck::wait(300);   // a new size draws it again after a pause
    page->refreshNow();
    checkPage(*page, "the Summary", check, true, 60);
    save(w, shots, "summary");
    std::set<QString> left;
    int cards = 0;
    const auto look = [&] {
        QApplication::processEvents();
        page->waitForDps();
        QApplication::processEvents();
        for (QWidget* top : QApplication::topLevelWidgets()) {
            if (top == &w || !top->isVisible()) continue;
            if (++cards; cards % 12 == 1) save(*top, shots, QString("summary_card_%1").arg(cards));
            for (const QString& t : textsIn(*top, true))
                if (english(t)) left.insert(t);
        }
    };
    std::vector<QPointer<QWidget>> targets;   // drawn again, the page's pictures are new ones
    for (QWidget* c : page->findChildren<QWidget*>("summaryHover")) targets.push_back(c);
    for (const QPointer<QWidget>& c : targets) {
        if (!c) continue;
        const QVariant point = c->property("hoverPoint");
        const QPointF at = point.isValid() ? QPointF(point.toPoint()) : QPointF(c->rect().center());
        QEnterEvent enter(at, at, c->mapToGlobal(at));
        QApplication::sendEvent(c, &enter);
        look();
        QEvent leave(QEvent::Leave);
        if (c) QApplication::sendEvent(c, &leave);
        for (QWidget* top : QApplication::topLevelWidgets())
            if (top != &w && top->isVisible()) top->hide();
    }
    std::vector<QPointer<ItemTile>> tiles;
    for (ItemTile* tile : page->findChildren<ItemTile*>("summaryGear")) tiles.push_back(tile);
    for (const QPointer<ItemTile>& tile : tiles) {
        if (!tile || tile->id() <= 0) continue;
        emit tile->hovered();
        look();
        if (tile) emit tile->left();
    }
    for (const QString& t : left) lines << "     in English: " + t;
    check(cards > 20 && left.size() <= 3, QString("the Summary's %1 cards: %2 texts in English").arg(cards).arg(left.size()));
    page->setSectionCollapsed("Hero", true);
    checkPage(*page, "the Summary, a section folded", check, true, 50);
    page->resetSections();

    const nlohmann::json none = nlohmann::json::object();
    SummaryPage empty({w.findChild<HeroEditor*>(), w.findChild<SkillsEditor*>(), w.findChild<GearEditor*>(), w.findChild<TalentEditor*>(),
                       w.findChild<SlateEditor*>(), w.findChild<PactEditor*>(), w.findChild<FollowerEditor*>(), &none, &none});
    empty.showAllSections();
    empty.setBuild(&none);
    empty.refreshNow();
    checkPage(empty, "the Summary of an empty build", check, false, 30);
    empty.resetSections();
    page->refreshNow();
    const auto* undo = windowcheck::action(w, lang::running() == "ru" ? QString::fromUtf8("Отменить") : QString::fromUtf8("撤销"));
    check(undo && !undo->isEnabled(), "the Summary changes nothing in the build");
}

// Notes, on a tab without any and beside another tab's; what is stored stays as typed.
void checkNotes(MainWindow& w, const Check& check, const QString& shots) {
    auto* notes = w.findChild<NotesPage*>("notesPage");
    check(notes != nullptr, "the Notes tab is there");
    if (!notes) return;
    showResult(w, notes);
    showTab(w, "hero");
    checkPage(*notes, "Notes", check, true, 12);
    check(!english(notes->editor()->placeholderText()) && notes->editor()->placeholderText().size() > 20,
          "an empty note says what it is for: " + notes->editor()->placeholderText());
    notes->editor()->insertPlainText("x");
    showTab(w, "gear");
    checkPage(*notes, "Notes beside another tab's", check, true, 13);
    save(w, shots, "notes");
    showTab(w, "hero");
    notes->editor()->clear();
    check(notes->notedTabs() == 0, "the note is gone again");
}

// Every row of a results tree for each skill it can be shown for: its texts, values and hover texts. `most` is how many may
// be in English (what tlidb has no translation of).
void checkTree(MainWindow& w, const QString& tree, const QString& what, int least, int most, const Check& check, QStringList& lines, const QString& shots) {
    auto* page = w.findChild<QTreeWidget*>(tree);
    auto* skill = w.findChild<QComboBox*>("sheetSkill");
    check(page && skill, what + " is there");
    if (!page || !skill) return;
    showResult(w, page);
    std::set<QString> seen, left;
    const int before = skill->currentIndex();
    for (int s = 0; s < skill->count(); ++s) {
        skill->setCurrentIndex(s);
        QApplication::processEvents();
        for (QTreeWidgetItemIterator it(page); *it; ++it) {
            const QString shown = (*it)->text(0) + " | " + (*it)->data(0, Qt::UserRole).toString();
            if (!seen.insert(shown).second) continue;
            if (english(shown)) left.insert(shown + "   <- " + (*it)->data(0, Qt::UserRole + 1).toString() + " | " + (*it)->data(0, Qt::UserRole + 2).toString());
        }
    }
    skill->setCurrentIndex(before);
    page->expandAll();
    save(w, shots, tree);
    if (!shots.isEmpty()) {
        page->verticalScrollBar()->setValue(page->verticalScrollBar()->maximum() / 2);
        save(w, shots, tree + "_2");
    }
    for (const QString& t : left) lines << "     in English: " + t;
    check(static_cast<int>(seen.size()) >= least && static_cast<int>(left.size()) <= most,
          QString("%1's %2 rows over %3 skills: %4 in English").arg(what).arg(seen.size()).arg(skill->count()).arg(left.size()));
}

// The cards of the changes the shown sets make, and what is in English on them. The page draws its sets again when it likes
// (prices, a changed build), which deletes the rows: they are asked for anew then, and the look goes on where it was.
void lookAtChanges(UpgradesPage& page, std::set<QString>& left, int& cards, const QString& shots) {
    const auto rows = [&] {
        std::vector<QPointer<QWidget>> found;
        for (UpgradeCard* c : page.findChildren<UpgradeCard*>()) {
            if (!c->isVisible()) continue;
            for (QWidget* w : c->findChildren<QWidget*>())
                if (w->property("upgradeChangeIndex").isValid() && w->isVisible()) found.emplace_back(w);
        }
        return found;
    };
    std::vector<QPointer<QWidget>> changes = rows();
    for (std::size_t i = 0; i < changes.size(); ++i) {
        if (!changes[i] || !changes[i]->isVisible()) {
            QApplication::processEvents();   // the new rows are shown with the next events
            changes = rows();
        }
        if (i >= changes.size()) break;
        const QPointer<QWidget> w = changes[i];
        const QPointF at(2, 2);
        QEnterEvent enter(at, at, w->mapToGlobal(at));
        QApplication::sendEvent(w, &enter);
        std::vector<QPointer<QWidget>> tops;
        for (QWidget* top : QApplication::topLevelWidgets()) tops.emplace_back(top);
        for (const QPointer<QWidget>& top : tops) {
            if (!top || !top->isVisible() || !(top->inherits("ItemCardPopup") || top == SkillCard::instance())) continue;
            for (const QString& t : textsIn(*top, true))
                if (english(t)) left.insert(t);
            if (++cards % 6 == 1) save(*top, shots, QString("upgrade_card_%1").arg(cards));   // last: it lets the page redraw
        }
        QEvent leave(QEvent::Leave);
        if (w) QApplication::sendEvent(w, &leave);
        SkillCard::hideNow();
    }
}

// Upgrades: its rules, the sets of each kind of change with their cards, the stat weights and the parts.
void checkUpgrades(MainWindow& w, const Check& check, QStringList& lines, const QString& shots) {
    auto* page = w.findChild<UpgradesPage*>();
    auto* find = page ? page->findChild<QPushButton*>("findUpgrades") : nullptr;
    auto* rules = page ? page->findChild<QToolButton*>("upgradeRulesButton") : nullptr;
    check(page && find && rules, "the Upgrades tab is there");
    if (!page || !find || !rules) return;
    showResult(w, page);
    checkPage(*page, "Upgrades before a search", check, false, 40);
    rules->click();
    page->findChild<QSpinBox*>("ruleMaxHit")->setValue(1);
    for (const char* name : {"ruleElemental", "ruleLife"}) page->findChild<QComboBox*>(name)->setCurrentIndex(1);
    checkPage(*page, "its rules", check, false, 40);
    save(w, shots, "upgrades_rules");
    page->findChild<QPushButton*>("clearUpgradeRules")->click();
    std::set<QString> left;
    int cards = 0;
    const std::vector<std::vector<const char*>> kinds = {{"ruleAffixes", "ruleLegendaries", "ruleSupports"}, {"ruleMemories"}, {"rulePacts"}, {"ruleTalents"}};
    for (std::size_t k = 0; k < kinds.size(); ++k) {   // each kind by itself
        for (std::size_t o = 0; o < kinds.size(); ++o)
            for (const char* name : kinds[o]) page->findChild<QCheckBox*>(name)->setChecked(o == k);
        find->click();
        page->waitForTest();
        windowcheck::wait(50);
        checkPage(*page, QString("the sets of kind %1").arg(k + 1), check, false, 50);
        save(w, shots, QString("upgrades_%1").arg(k + 1));
        lookAtChanges(*page, left, cards, shots);
    }
    page->findChild<QPushButton*>("clearUpgradeRules")->click();
    for (const QString& t : left) lines << "     in English: " + t;
    check(cards > 8 && left.empty(), QString("the %1 cards of changes: %2 texts in English").arg(cards).arg(left.size()));
    page->calculate();
    page->waitForTest();
    checkPage(*page, "the stat weights and the parts", check, false, 60);
    auto* tabs = page->findChild<QTabWidget*>("upgradeTabs");
    for (int i : {1, 2, 0}) {
        tabs->setCurrentIndex(i);
        if (i > 0) save(w, shots, QString("upgrades_tab%1").arg(i));
    }
}

// The Dummy before and after a run, and its Advanced window with both starts.
void checkDummy(MainWindow& w, const Check& check, const QString& shots) {
    auto* page = w.findChild<DummyPage*>("dummyPage");
    check(page != nullptr, "the Dummy tab is there");
    if (!page) return;
    showResult(w, page);
    checkPage(*page, "the Dummy", check, false, 30);
    const auto run = [](DummyPage& on) {
        on.findChild<QComboBox*>("dummyMode")->setCurrentIndex(1);   // Instant
        on.findChild<QPushButton*>("dummyRecount")->click();
        QApplication::processEvents();
    };
    run(*page);
    checkPage(*page, "the Dummy after a run", check, false, 50);
    save(w, shots, "dummy");
    page->findChild<QPushButton*>("dummyAdvanced")->click();
    auto* advanced = w.findChild<DummyPage*>("advancedDummyPage");
    check(advanced != nullptr, "the Advanced Dummy opens");
    if (!advanced) return;
    for (int start : {0, 1}) {
        advanced->findChild<QComboBox*>("dummyStart")->setCurrentIndex(start);
        run(*advanced);
        checkPage(*advanced, "the Advanced Dummy", check, false, 45);
        QStringList left;
        for (const QString& name : advanced->timelineNames())
            if (english(name)) left << name;
        check(advanced->timelineRows() > 0 && left.isEmpty(),
              QString("its timelines' %1 rows: %2 in English %3").arg(advanced->timelineRows()).arg(left.size()).arg(left.join(", ")));
    }
    save(*advanced, shots, "dummy_advanced");
    advanced->window()->close();
}

// The Netherrealm with every Compass and Probe in turn and every affix kept by hand: tlidb has no page of a map's affixes, so
// those stay in English and only what stands beside them is read.
void checkNetherrealm(MainWindow& w, const Check& check, QStringList& lines, const QString& shots) {
    auto* page = w.findChild<NetherrealmPage*>("netherrealmPage");
    check(page != nullptr, "the Netherrealm tab is there");
    if (!page) return;
    showResult(w, page);
    page->findChild<QCheckBox*>("netherrealmFollow")->setChecked(false);
    auto* mark = page->findChild<QComboBox*>("netherrealmTimemark");
    auto* clear = page->findChild<QPushButton*>("netherrealmClear");
    clear->click();
    page->calculate();
    checkPage(*page, "the Netherrealm without affixes", check, false, 20);
    page->findChild<QPushButton*>("netherrealmAll")->click();   // every stat
    std::set<QString> left, affixes;
    const auto look = [&] {
        page->calculate();
        for (const QString& t : textsIn(*page, false))
            if (!affixes.contains(t) && english(t)) left.insert(t);
    };
    int items = 0;
    for (const nlohmann::json& i : page->maps()["items"]) {
        const QString name = QString::fromStdString(i["name"]);
        const bool probe = i["kind"] == "Probe";
        if (i["kind"] == "Season Compass") continue;
        mark->setCurrentIndex(mark->findData(probe && name.contains("Deep Space") ? "Deep Space" : "Profound TM8"));
        page->setSlot(probe ? NetherrealmPage::kProbe : NetherrealmPage::kFirstCompass, name);
        if (page->slotNames().contains(name)) ++items;
        for (const SlotTile* tile : page->findChildren<SlotTile*>())
            for (const QString& t : {tile->text(), tile->toolTip(), tile->accessibleName()})
                if (english(t)) left.insert(t);
    }
    look();
    check(items > 90 && left.empty(), QString("its %1 Compasses and Probes: %2 texts in English %3").arg(items).arg(left.size()).arg(QStringList(left.begin(), left.end()).join(" | ").left(600)));
    save(w, shots, "netherrealm_items");
    left.clear();
    // Every activity's row, and the Void Chart's window with each constellation.
    clear->click();
    page->addActivity("Tartarus");
    for (const auto& c : page->chart().constellations()) page->addActivity(QString::fromStdString(c.activity));
    look();
    VoidChartWindow* chart = page->openChart();
    for (const QString& t : textsIn(*chart, false))
        if (english(t)) left.insert(t);
    for (const auto& c : page->chart().constellations())
        if (english(constellationName(c.name))) left.insert(constellationName(c.name));
    if (!shots.isEmpty()) chart->grab().save(shots + "/void_chart.png");
    chart->close();
    check(page->activityKeys().size() == 22 && left.empty(), QString("its activities and Void Chart: %1 texts in English %2").arg(left.size()).arg(QStringList(left.begin(), left.end()).join(" | ").left(600)));
    left.clear();
    const QStringList kept = page->knownAffixes();
    qsizetype at = 0;
    for (int part = 0; at < kept.size(); ++part) {   // some at a time, as a map has them
        clear->click();
        for (; at < kept.size() && page->affixes().size() < 12; ++at) {
            const QString& affix = kept[at];
            affixes.insert(affix);
            affixes.insert(affix.left(1).toUpper() + affix.mid(1));
            page->addAffix(affix);
        }
        look();
        if (part == 1) save(w, shots, "netherrealm");
    }
    // The tooltip of what is not counted lists affixes.
    std::erase_if(left, [&](const QString& t) { return std::ranges::all_of(t.split('\n'), [&](const QString& l) { return affixes.contains(l) || !english(l); }); });
    check(left.empty(), QString("beside its %1 affixes: %2 texts in English %3").arg(kept.size()).arg(left.size()).arg(QStringList(left.begin(), left.end()).join(" | ").left(3000)));
    // The check's build is immune to many, which then say no more than that: what each says by itself.
    left.clear();
    for (const QString& affix : kept)
        if (const QString note = enginewords::shown(QString::fromStdString(tob::readMapLine(affix.toStdString()).note)); english(note)) left.insert(note);
    check(left.empty(), QString("the notes of each affix by itself: %1 in English %2").arg(left.size()).arg(QStringList(left.begin(), left.end()).join(" | ").left(3000)));
    // The list behind a slot.
    clear->click();
    page->findChildren<SlotTile*>()[NetherrealmPage::kFirstCompass]->click();
    QApplication::processEvents();
    for (PickPopup* popup : page->findChildren<PickPopup*>()) {
        if (!popup->isVisible()) continue;
        checkPage(*popup, "its list of Compasses", check, false, 30);
        save(*popup, shots, "netherrealm_compasses");
        popup->close();
    }
    lines << QString("     the Netherrealm's affixes, English on purpose: %1").arg(affixes.size());
}

} // namespace

void windowcheck::languageResults(MainWindow& w, const Check& check, QStringList& lines) {
    check(lang::running() == qEnvironmentVariable("TOB_LANG") && !lang::english(), "the app runs in the language asked for: " + lang::running());
    const QString shots = qEnvironmentVariable("TOB_LANGUAGE_SHOT");   // as in language()
    if (!shots.isEmpty()) useRealFonts(w);
    checkSummary(w, check, lines, shots);
    checkNotes(w, check, shots);
    checkTree(w, "sheetTree", "the Sheet", 200, 0, check, lines, shots);
    checkTree(w, "calcsTree", "Calcs", 40, 0, check, lines, shots);
    checkUpgrades(w, check, lines, shots);
    checkDummy(w, check, shots);
    checkNetherrealm(w, check, lines, shots);
}
