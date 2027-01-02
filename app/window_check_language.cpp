// The window check's language run (Lang.h), three starts of their own with TOB_LANG=zh_CN or ru, side by side: no English is
// left but what is known to be (kEnglish, and the game lines tlidb's pages do not have, listed in the report), and the build is
// the same as in English. Here the first two: Settings, the menus and their windows, the Main panel, the Gear and Skills tabs, the
// New item window and the Crafter; then the Hero, Talents, Slates, Pactspirits, Follower and Config tabs. The third, the
// Summary and the results beside the build, is window_check_language_results.cpp.
#include "window_check_language.h"

#include "BuildBrowser.h"
#include "ConfigPage.h"
#include "CraftBoard.h"
#include "CraftDialog.h"
#include "DpsStrip.h"
#include "Editors.h"
#include "FeedbackCheck.h"
#include "FollowerEditor.h"
#include "GearView.h"
#include "HeroEditor.h"
#include "Lang.h"
#include "LoadoutBar.h"
#include "MainWindow.h"
#include "VersionsDialog.h"
#include "NewItemWizard.h"
#include "PactEditor.h"
#include "PositionBox.h"
#include "PrismDialog.h"
#include "SettingsDialog.h"
#include "SkillCard.h"
#include "SkillPicker.h"
#include "SlateEditor.h"
#include "TalentEditor.h"

#include "tob/ModParser.h"

#include "tob/Pactspirits.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QEnterEvent>
#include <QEvent>
#include <QFile>
#include <QFontDatabase>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QTabBar>
#include <QTabWidget>
#include <QSpinBox>
#include <QTableWidget>
#include <QThread>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <set>

namespace langcheck {

namespace {

// Names that stay as they are: files, programs, what is typed in English, and units.
QString withoutKnown(QString text) {
    static const QRegularExpression known(
        "<[^>]*>|&nbsp;|&middot;|https?://\\S+|torchofbuilding://|Open in TorchOfBuilding|TorchOfBuilding|Torchlight Infinite|TLI Companion|UE_game\\.log|Saved\\\\Logs|"
        "GitHub|Windows|\\bOBS\\b|\\bLv ?\\d*\\b|\\bLv $|\\bOK\\b|\\bI{2,3}\\b|OLED|DPS|Ctrl|Shift|Delete|\\bEsc\\b|\\bAlt\\b|F5|\\b\\d+x\\b|\\b\\d+(\\.\\d+)?\\s?[KMBTs]\\b|\\b[LRMO]\\b|English|"
        "Language|draft|issue|\\bID\\b|Custom modifiers|Crafter|TOB1:|tlicompanion\\.com|API|XD Inc|Discord|json|Tab\\b|tlidb|\\b[A-Z]{2}\\d\\b|\\bFE\\b|"
        "\\b[A-Z]:\\\\\\S*(?: \\S+)*|\\\\\\S+|\\.\\.\\./\\S+");   // a path, whole or from Documents on (on Linux ".../builds")
    return text.remove(known);
}
} // namespace

bool english(const QString& text) {
    static const QRegularExpression word("[A-Za-z]{2,}");
    return withoutKnown(text).contains(word);
}

// What a widget and all in it show or say on hover, but for text the player typed or the build holds.
QStringList textsIn(const QWidget& page, bool shownOnly) {
    QStringList out;
    for (const QWidget* w : page.findChildren<QWidget*>()) {
        if (shownOnly && !w->isVisibleTo(&page)) continue;   // the Crafter keeps its choices in lists out of sight
        if (const auto* slot = qobject_cast<const BoardSlot*>(w)) out << slot->shownText();
        else if (const auto* row = qobject_cast<const PickRow*>(w)) out << row->shown();
        else if (const auto* tabs = qobject_cast<const QTabBar*>(w))
            for (int i = 0; i < tabs->count(); ++i) out << tabs->tabText(i);
        out << w->toolTip();
        if (const auto* label = qobject_cast<const QLabel*>(w)) out << label->text();
        else if (const auto* button = qobject_cast<const QAbstractButton*>(w)) out << button->text();
        else if (const auto* edit = qobject_cast<const QLineEdit*>(w)) out << edit->placeholderText();
        else if (const auto* box = qobject_cast<const QComboBox*>(w))
            for (int i = 0; i < box->count(); ++i) out << box->itemText(i);
        else if (const auto* list = qobject_cast<const QListWidget*>(w))
            for (int i = 0; i < list->count(); ++i) out << list->item(i)->text();
        else if (const auto* group = qobject_cast<const QGroupBox*>(w)) out << group->title();
        else if (const auto* number = qobject_cast<const QSpinBox*>(w)) out << number->prefix() + number->suffix() << number->specialValueText();
        else if (const auto* table = qobject_cast<const QTableWidget*>(w)) {
            for (int c = 0; c < table->columnCount(); ++c)
                if (const auto* head = table->horizontalHeaderItem(c)) out << head->text() << head->toolTip();
            for (int r = 0; r < table->rowCount(); ++r)
                for (int c = 0; c < table->columnCount(); ++c)
                    if (const auto* cell = table->item(r, c)) out << cell->text() << cell->toolTip();
        }
    }
    out.removeAll(QString());
    out.removeDuplicates();
    return out;
}

void checkPage(const QWidget& page, const QString& what, const Check& check, bool shownOnly, int least) {
    const QStringList texts = textsIn(page, shownOnly);
    QStringList left;
    for (const QString& t : texts)
        if (english(t)) left << "\"" + t + "\"";
    check(texts.size() >= least && left.isEmpty(), QString("%1: %2 texts, none in English %3").arg(what).arg(texts.size()).arg(left.join(", ")));
}

nlohmann::json openedBuild() {
    QFile file(QSettings().value("recentBuilds").toStringList().value(0));
    return file.open(QIODevice::ReadOnly) ? nlohmann::json::parse(file.readAll().toStdString(), nullptr, false) : nlohmann::json();
}

bool translatedText(const nlohmann::json& json) {
    return QString::fromStdString(json.dump()).contains(QRegularExpression("[\\p{Han}\\p{Cyrillic}]"));
}

void showTab(MainWindow& w, const QString& name) {
    for (QTabWidget* tabs : w.findChildren<QTabWidget*>())
        if (tabs->objectName() == "editTabs")
            for (int i = 0; i < tabs->count(); ++i)
                if (tabs->tabBar()->tabData(i).toString() == name) tabs->setCurrentIndex(i);
    QApplication::processEvents();
}

// The offscreen platform knows no fonts: for pictures, the ones the real window has (lang::start).
void useRealFonts(MainWindow& w) {
    const QDir fonts(qEnvironmentVariable("WINDIR") + "/Fonts");
    for (const char* file : {"segoeui.ttf", "msyh.ttc", "msyhbd.ttc"}) QFontDatabase::addApplicationFont(fonts.filePath(file));
    QFont font("Segoe UI", 9);
    font.setFamilies({"Segoe UI", "Microsoft YaHei"});
    QApplication::setFont(font);
    for (QWidget* widget : w.findChildren<QWidget*>()) {   // those that took a font of their own before
        QFont own = widget->font();
        own.setFamilies(font.families());
        widget->setFont(own);
    }
    QApplication::processEvents();
}

} // namespace langcheck

namespace {

using namespace langcheck;

void checkLines(const Check& check) {
    QStringList numbers;
    check(lang::key("Adds 12(10-15) - (3–4) Damage", &numbers) == "Adds # - # Damage" && numbers == QStringList({"12(10-15)", "(3–4)"}),
          "a line's rolls and ranges are told from its words");
    check(lang::line("+52 Max Life") != "+52 Max Life" && lang::line("+52 Max Life").contains("+52"), "a rolled line keeps its roll: " + lang::line("+52 Max Life"));
    const QString taken = lang::line("-30% additional damage taken while Energy Shield is active");
    check(taken.contains("-30%") && !english(taken), "a line whose range is below zero is found by its roll: " + taken);
    check(lang::name("Belt") == QString::fromUtf8(lang::running() == "ru" ? "Пояс" : "腰带"), "gear types have their names");
    check(lang::line("No such line 5") == "No such line 5", "a line without a translation stays as it is");
}

// The New item window and the Crafter on each kind of item: nothing in English, and the item as in English.
void checkCrafting(const GearEditor& gear, const nlohmann::json& build, const Check& check, const QString& shots) {
    const CraftData& data = gear.craftData();
    const auto save = [&](QWidget& window, const QString& name) {
        if (!shots.isEmpty()) window.grab().save(QDir(shots).filePath(name + ".png"));
    };
    NewItemWizard wizard(data, [&gear](const nlohmann::json& item) { return gear.cardForItem(item); });
    wizard.show();
    save(wizard, "wizard_kinds");
    int pages = 0, items = 0;
    QStringList left;
    const auto look = [&] {
        ++pages;
        items += static_cast<int>(wizard.itemNames().size());
        for (const QString& t : textsIn(wizard, true))
            if (english(t)) left << t;
        for (const ItemTile* tile : wizard.page()->findChildren<ItemTile*>())
            if (!tile->isHidden())
                for (const QString& t : {tile->accessibleName(), tile->caption()})
                    if (english(t)) left << t;
    };
    look();   // the kinds
    wizard.chooseKind("Crafted Item");
    look();
    save(wizard, "wizard_slots");
    for (const QString& slot : wizard.slotNames()) {
        wizard.chooseSlot(slot);
        look();
        if (slot != "Weapon") continue;
        save(wizard, "wizard_weapons");
        for (const QString& type : wizard.typeNames()) {
            wizard.chooseType(type);
            look();
        }
    }
    for (const char* kind : {"Vorax Crafting", "Legendary"}) {
        wizard.chooseKind(kind);
        look();
        save(wizard, QString("wizard_") + kind[0]);
    }
    left.removeDuplicates();
    check(pages == 33 && items > 900 && left.isEmpty(), QString("New item: %1 pages with %2 items, none in English %3").arg(pages).arg(items).arg(left.join(", ")));
    wizard.chooseSlot("Helmet");
    const auto all = wizard.itemNames().size();
    wizard.searchItems("Malign");
    const auto byEnglish = wizard.itemNames();
    wizard.searchItems(lang::name("Malign Embrace"));
    check(all > 1 && byEnglish.contains("Malign Embrace") && wizard.itemNames() == QStringList{"Malign Embrace"}, "New item: the search takes both languages");
    save(wizard, "wizard_items");

    struct Case {
        const char* name;
        const char* slot;
        nlohmann::json craft;
        std::vector<int> board;   // the slots to look at
        int tabs;
    };
    const auto crafted = [](const char* type, const char* base) { return nlohmann::json{{"kind", "crafted"}, {"type", type}, {"base", base}, {"ilvl", 100}}; };
    nlohmann::json corroded = crafted("INT Helmet", "Long Night Sorcerer's Mask");
    corroded["corrosion"] = "mutation";
    const auto legendary = [](const char* name, const char* corrosion) {
        return nlohmann::json{{"kind", "legendary"}, {"legendary", {{"name", name}}}, {"corrosion", corrosion}};
    };
    for (const Case& c : std::vector<Case>{{"wand", "Main Hand", crafted("Wand", "Headless Cleric Wand"), {0, 3, 6, 8}, 3},
                                           {"belt", "Belt", crafted("Belt", "Elder Sage Girdle"), {0, 7}, 3},
                                           {"mutated_helmet", "Helmet", corroded, {0, 8}, 3},
                                           {"vorax", "Chest", {{"kind", "vorax"}, {"type", "Vorax Limb: Chest"}, {"ilvl", 100}}, {0, 3}, 4},
                                           {"legendary", "Helmet", legendary("Malign Embrace", "desecration"), {}, 0},
                                           {"legendary_random", "Belt", legendary("Pantheon's Elegy", "none"), {7}, 3},
                                           {"legendary_mutation", "Chest", legendary("Royal Cycle", "mutation"), {}, 0},
                                           {"legendary_aember", "Gloves", legendary("First Aember", "aember"), {}, 0}}) {
        CraftDialog dialog(data, c.slot, {{"slot", c.slot}, {"craft", c.craft}});
        dialog.resize(1280, 860);
        dialog.show();
        QStringList texts = textsIn(dialog, true), wrong;
        for (const int slot : c.board)
            for (int tab = 0; tab < c.tabs; ++tab) {
                dialog.selectSlot(slot);
                dialog.setPickerTab(tab);
                if (c.tabs == 4 && tab == 3) dialog.chooseOrgan("Silent Avowal");
                QApplication::processEvents();
                texts << textsIn(dialog, true);
                save(dialog, QString("crafter_%1_%2_%3").arg(c.name).arg(slot).arg(tab));
                // The first line that can be picked, so the slot and its roll show one too.
                if (tab == 0 && !dialog.pickerLines().isEmpty()) {
                    for (const QString& line : dialog.pickerLines()) {
                        dialog.pickLine(line);
                        if (dialog.slotText(slot) != "Empty affix") break;
                    }
                    texts << textsIn(dialog, true);
                }
            }
        for (int i = 0; i < dialog.legendaryBoardLines().size(); ++i) {
            dialog.selectLegendaryLine(i);
            QApplication::processEvents();
            texts << textsIn(dialog, true);
        }
        save(dialog, QString("crafter_%1").arg(c.name));
        texts.removeDuplicates();
        for (const QString& t : texts)
            if (english(t)) wrong << "\"" + t + "\"";
        check(texts.size() > 10 && wrong.isEmpty(), QString("the Crafter, %1: %2 texts, none in English %3").arg(c.name).arg(texts.size()).arg(wrong.join(", ")));
        const nlohmann::json made = dialog.item();
        const std::string wanted = c.craft.contains("legendary") ? c.craft["legendary"].value("name", "") : c.craft.value("base", c.craft.value("type", ""));
        check(!translatedText(made) && !made["lines"].empty() && made.value("name", "") == wanted, QString("the Crafter, %1: the item is in English").arg(c.name));
        check(CraftDialog(data, c.slot, made).item() == made, QString("the Crafter, %1: opened again, the item is the same").arg(c.name));
    }
    // The build's items, made in English, come back from the Crafter as they are.
    int same = 0, all_ = 0;
    for (const auto& item : build.value("inventory", nlohmann::json::array())) {
        if (!item.contains("craft")) continue;
        ++all_;
        const nlohmann::json again = CraftDialog(data, QString::fromStdString(item.value("slot", "")), item).item();
        same += again["lines"] == item["lines"] && again["name"] == item["name"];
    }
    check(all_ > 0 && same == all_, QString("the Crafter gives %1 of the build's %2 items back as they were").arg(same).arg(all_));

    // Two choices of a list that read the same in the language would share one DPS figure (ModDpsDelegate goes by the text).
    std::set<QString> twice;
    const auto unlike = [&twice](const nlohmann::json& list) {
        std::map<QString, std::string> seen;
        for (const auto& t : list) {
            if (!t.is_string()) continue;
            const auto [at, fresh] = seen.emplace(lang::line(QString::fromStdString(t.get<std::string>()).replace(" | ", "\n")), t.get<std::string>());
            if (!fresh && at->second != t.get<std::string>()) twice.insert(at->first);
        }
    };
    unlike(data.crafting["blending"]);
    for (const auto& type : data.gearTypes)
        if (type.is_object()) unlike(type.value("corrosion_base", nlohmann::json::array()));
    for (const auto& l : data.legendaries)
        if (l.is_object())
            for (const auto& options : l.value("variants", nlohmann::json::object())) unlike(options);
    check(twice.empty(), "no two choices of a list read the same in the language " + QStringList(twice.begin(), twice.end()).join(", "));
}

// The menus, the tabs' names, the Main panel, the loadouts and the windows the menus open.
void checkMain(MainWindow& w, const Check& check, const QString& shots) {
    const auto save = [&](QWidget& widget, const QString& name) {
        QApplication::processEvents();
        if (!shots.isEmpty()) widget.grab().save(QDir(shots).filePath(name + ".png"));
    };
    QStringList left;
    int entries = 0;
    for (const QToolButton* button : w.findChild<QToolBar*>()->findChildren<QToolButton*>())
        if (QMenu* menu = button->menu()) {
            QStringList texts{button->text()};
            for (const QAction* a : menu->actions()) texts << a->text() << a->toolTip();
            entries += static_cast<int>(menu->actions().size());
            for (const QString& t : texts)
                if (english(t)) left << t;
            menu->adjustSize();
            save(*menu, QString("menu_%1").arg(entries));
        }
    // The update notice at the right of the menu bar.
    const updater::Release newer{.version = "99.99.99-alpha"};
    w.showUpdateNotice(&newer);
    if (auto* notice = w.findChild<QToolButton*>("updateNotice"))
        for (const QString& t : {notice->text(), notice->toolTip().remove("-alpha")})
            if (++entries; english(t)) left << t;
    save(w, "update_notice");
    w.showUpdateNotice(nullptr);
    for (const QTabWidget* tabs : w.findChildren<QTabWidget*>())
        if (tabs->objectName() == "editTabs" || tabs->objectName() == "resultTabs")
            for (int i = 0; i < tabs->count(); ++i)
                if (++entries; english(tabs->tabText(i))) left << tabs->tabText(i);
    check(entries > 30 && left.isEmpty(), QString("the menus and tabs: %1 names, none in English %2").arg(entries).arg(left.join(", ")));

    auto* results = w.findChild<QTabWidget*>("resultTabs");
    auto* bar = w.findChild<LoadoutBar*>();
    check(results && bar, "the results and the loadout bar are there");
    if (!results || !bar) return;
    results->setCurrentIndex(0);
    auto* crit = w.findChild<QPushButton*>("maxHitCrit");
    auto* picker = w.findChild<QComboBox*>("dpsSkill");
    save(w, "main");
    for (int i = 0; i < std::max(1, picker->count()); ++i) {
        picker->setCurrentIndex(i);
        crit->setChecked(i % 2 == 1);
        QApplication::processEvents();
        checkPage(*results->widget(0), QString("the Main panel, skill %1").arg(i + 1), check, true);
    }
    crit->setChecked(false);
    picker->setCurrentIndex(0);
    save(*results->widget(0), "main_panel");
    checkPage(*bar, "the loadout bar", check, false, 3);
    if (LoadoutDialog* loadouts = bar->openEditor()) {
        bar->waitForDps();
        QStringList header;
        for (int c = 0; c < loadouts->table()->columnCount(); ++c)
            if (const QString t = loadouts->table()->horizontalHeaderItem(c)->text(); english(t)) header << t;
        for (int c = 0; c < loadouts->table()->columnCount(); ++c)
            if (const auto* cell = loadouts->table()->item(0, c); cell && english(cell->text())) header << cell->text();
        check(header.isEmpty(), "the loadouts' table is translated " + header.join(", "));
        checkPage(*loadouts, "Edit Loadouts", check);
        save(*loadouts, "loadouts");
        loadouts->hide();
    }
    if (auto* open = w.findChild<QAction*>("versionHistoryOpen")) open->trigger();
    auto* history = w.findChild<VersionHistory*>();
    check(history != nullptr, "the version history opens");
    if (history) {
        checkPage(*history, "Version history", check);
        save(*history, "versions");
        history->hide();
    }

    // The windows the menus open wait for an answer: looked at and closed from inside.
    for (const char* name : {"gameImport", "importCode", "shareLink", "reportBug"}) {
        auto* entry = w.findChild<QAction*>(name);
        if (!entry || !entry->isVisible()) continue;
        bool seen = false;
        const auto look = [&](QWidget* window) {
            seen = true;
            checkPage(*window, QString("the window of ") + name, check, true, 3);
            save(*window, QString("window_") + name);
            window->close();
        };
        QTimer::singleShot(0, &w, [&] {
            if (QWidget* window = QApplication::activeModalWidget()) look(window);
        });
        entry->trigger();
        QApplication::processEvents();
        if (auto* report = w.findChild<QDialog*>("reportDialog"); report && !seen) look(report);
        check(seen, QString("the menu entry opens its window: ") + name);
    }
}

// How much of skills.json's text the game's own translation covers; what it leaves in English goes in the report.
void checkSkillText(const nlohmann::json& skills, const Check& check, QStringList& lines) {
    int names = 0, named = 0, rows = 0, found = 0;
    std::set<QString> left;
    const auto name = [&](const std::string& text) {
        const QString plain = QString::fromStdString(text);
        const bool translated = !english(lang::skill(plain)) || !english(lang::text(plain));
        names += 1;
        named += translated ? 1 : 0;
        if (!translated) left.insert("name: " + plain);
    };
    const auto row = [&](const nlohmann::json& list) {
        for (const std::string& text : list.get<std::vector<std::string>>()) {
            const QString plain = QString::fromStdString(text);
            const bool translated = !english(lang::text(plain));
            rows += 1;
            found += translated ? 1 : 0;
            if (!translated) left.insert(lang::key(plain));
        }
    };
    for (const auto& [skill, card] : skills.items()) {
        name(skill);
        for (const auto& tag : card["tags"]) name(tag.get<std::string>());
        for (const auto& [stat, value] : card["stats"].items())
            if (SkillCard::showsStat(QString::fromStdString(stat))) name(stat);
        for (const auto& block : card["description"]) row(block);
        for (const auto& level : card["levels"]) row(level["text"]);
        for (const auto& tier : card.value("tiers", nlohmann::json::array())) row(tier["lines"]);
    }
    for (const QString& l : left) lines << "     in English: " + l;
    check(names > 0 && named * 100 >= names * 99, QString("skills: %1 of %2 names, tags and stats are translated").arg(named).arg(names));
    check(rows > 0 && found * 100 >= rows * 95, QString("skills: %1 of %2 lines are translated").arg(found).arg(rows));
}

// The Skills tab on every skill and support of the build, its pickers and its hover card: nothing in English, and the
// build as it was.
void checkSkills(MainWindow& w, const Check& check, QStringList& lines, const QString& shots) {
    showTab(w, "skills");
    auto* skills = w.findChild<SkillsEditor*>();
    check(skills != nullptr, "the Skills tab is there");
    if (!skills) return;
    const auto save = [&](QWidget& widget, const QString& name) {
        QApplication::processEvents();
        if (!shots.isEmpty()) widget.grab().save(QDir(shots).filePath(name + ".png"));
    };
    std::set<QString> left;
    int pages = 0, texts = 0;
    for (const QString kind : {"active", "passive"})
        for (int i = 0; i < (kind == "active" ? 5 : 4); ++i) {
            skills->selectSkillForTest(kind.toStdString(), i);
            for (int support = 0; support < 5; ++support) {
                skills->selectSupportForTest(support);
                const QStringList shown = textsIn(*skills, true);
                ++pages;
                texts += static_cast<int>(shown.size());
                for (const QString& t : shown)
                    if (english(t)) left.insert(kind + ": " + t);
                if (support == 0 || support == 2) save(w, QString("skills_%1%2_%3").arg(kind).arg(i + 1).arg(support + 1));
            }
        }
    check(texts > pages && left.empty(), QString("the Skills tab: %1 texts on %2 slots, none in English %3").arg(texts).arg(pages)
                                             .arg(QStringList(left.begin(), left.end()).join(", ")));

    const nlohmann::json& cards = skills->skillData();
    checkSkillText(cards, check, lines);

    skills->selectSkillForTest("active", 0);
    if (const auto picker = skills->skillPicker("active", 0)) {
        picker->show();
        checkPage(*picker, "the skill picker", check, true);
        save(*picker, "picker_skill");
        const QStringList all = picker->shownForTest();
        check(!all.isEmpty() && !all.join(' ').contains(QRegularExpression("[\\p{Han}\\p{Cyrillic}]")), "the skill picker's skills keep their English names");
        const QString one = all.value(0);
        for (const QString& text : {one, lang::skill(one)}) {
            picker->searchForTest(text);
            check(picker->shownForTest().contains(one), "the skill picker finds " + one + " by " + text);
        }
        picker->hide();
    } else check(false, "slot 1 has a skill picker");
    for (int slot : {0, 1, 2})   // the Medium's, the canvas supports' and a plain one
        if (const auto picker = skills->supportPicker(slot)) {
            picker->show();
            checkPage(*picker, QString("the support picker of slot %1").arg(slot + 1), check, true);
            save(*picker, QString("picker_support%1").arg(slot + 1));
            picker->hide();
        }

    const auto [name, level] = skills->cardForTest("active:1");
    if (const auto card = cards.find(name.toStdString()); card != cards.end()) {
        SkillCard::showFor(&*card, name, level, {}, QRect(10, 10, 20, 20), nullptr, nullptr, true);
        checkPage(*SkillCard::instance(), "the hover card of " + name, check);
        save(*SkillCard::instance(), "skill_card");
        SkillCard::showFor(&*card, name, level, {}, QRect(10, 10, 20, 20));
        const QStringList plain = textsIn(*SkillCard::instance(), false);
        check(!plain.join(' ').contains(QRegularExpression("[\\p{Han}\\p{Cyrillic}]")), "the card stays in English on tabs that are");
        SkillCard::hideNow();
    } else check(false, "slot 2's skill has a card");

    const auto* undo = w.findChild<QAction*>("undo");
    check(undo && !undo->isEnabled() && !w.windowTitle().contains('*'), "looking through the skills changes nothing in the build");
}

// The Hero tab: the build's own page, then on a copy every trait tree with each trait's card, the memories' windows and
// the Scent Bottles. Nothing in English, and both builds stay in it.
void checkHero(MainWindow& w, const nlohmann::json& build, const Check& check, QStringList& lines, const QString& shots) {
    showTab(w, "hero");
    auto* hero = w.findChild<HeroEditor*>();
    check(hero != nullptr, "the Hero tab is there");
    if (!hero) return;
    const auto save = [&](QWidget& widget, const QString& name) {
        QApplication::processEvents();
        if (!shots.isEmpty()) widget.grab().save(QDir(shots).filePath(name + ".png"));
    };
    checkPage(*hero, "the Hero tab", check, true);
    save(w, "hero");
    const auto* undo = w.findChild<QAction*>("undo");
    check(undo && !undo->isEnabled() && !w.windowTitle().contains('*'), "showing the Hero tab changes nothing in the build");

    // Every line and name of the traits and memories, whatever level or tier it is shown at.
    std::set<QString> left;
    int texts = 0, found = 0;
    const auto text = [&](const nlohmann::json& english_) {
        if (!english_.is_string()) return;
        const QString plain = QString::fromStdString(english_.get<std::string>());
        ++texts;
        if (english(lang::text(plain))) left.insert(plain);
        else ++found;
    };
    const nlohmann::json none = nlohmann::json::array();
    for (const auto& tree : hero->traitData())
        for (const auto& node : tree["nodes"]) {
            text(node["name"]);
            for (const auto& level : node["levels"]) {
                for (const char* part : {"affix", "server_affix"})
                    for (const auto& l : level.value(part, none)) text(l);
                for (const auto& herb : level.value("ingredients", none))
                    for (const char* part : {"kind", "name", "text"}) text(herb[part]);
            }
        }
    for (const auto& a : hero->craftingData().value("memory_revival", none)) text(a["text"]);
    for (const QString& l : left) lines << "     in English: " + l;
    check(texts > 1500 && found * 100 >= texts * 99, QString("traits and revivals: %1 of %2 texts are translated").arg(found).arg(texts));

    nlohmann::json copy = build;
    copy["memory_inventory"] = none;
    HeroEditor page(hero->traitData(), hero->craftingData());
    nlohmann::json skills;
    if (const auto* tab = w.findChild<SkillsEditor*>()) skills = tab->skillData();
    page.setSkills(skills);
    page.setBuild(&copy);
    page.resize(1300, 800);
    QElapsedTimer time;
    time.start();
    std::set<QString> wrong;
    int cards = 0;
    const auto look = [&](const QWidget& widget, const QString& what) {
        for (const QString& t : textsIn(widget, true))
            if (english(t)) wrong.insert(what + ": " + t);
    };
    for (const auto& tree : page.traitData()) {
        const QString slug = QString::fromStdString(tree["slug"].get<std::string>());
        page.chooseTree(slug);
        page.resetTraits();
        for (int pass = 0; pass < 4; ++pass)   // a linked tree's outer traits open pick by pick
            for (const auto& node : tree["nodes"]) {
                const QString name = QString::fromStdString(node["name"].get<std::string>());
                if (node.value("required_level", 0) > 1 && pass < 3 && !page.boardTraits().filter(name + "|picked").size()) page.clickTrait(name);
                if (pass % 3) continue;
                page.showTraitCard(name);
                look(*page.hoverCard(), slug);
                QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);   // the cards before it, else each look takes longer
                ++cards;
            }
        look(page, slug);
        if (slug == "Spacetime_Illusion" || slug == "The_Ultimate_One" || slug == "Creative_Genius") save(page, "hero_" + slug);
    }
    page.chooseTree("The_Ultimate_One");
    page.showTraitCard("I Arrive Alongside Destiny");
    save(*page.hoverCard(), "hero_card_trait");
    lines << QString("     the trait trees took %1 ms").arg(time.restart());
    check(cards > 300 && wrong.empty(), QString("the Hero tab: %1 trait cards on every tree, none in English %2").arg(cards).arg(QStringList(wrong.begin(), wrong.end()).join(", ")));
    wrong.clear();

    // A new memory in each slot, crafted, revived and enhanced; the pickers find an affix by either language.
    for (int slot = 0; slot < 3; ++slot) {
        page.newMemory(slot);
        QDialog* window = page.enhancingDialog(slot);
        window->show();
        for (int row = 0; row < 4; ++row) {
            page.selectAffix(slot, row);
            auto* list = window->findChild<QListWidget*>();
            const QString family = list->item(std::min(row + 1, list->count() - 1))->data(Qt::UserRole).toString();
            page.reconstruct(slot, family);
            QApplication::processEvents();
            look(*window, "enhancing");
        }
        if (slot == 0) {
            save(*window, "memory_reconstruct");
            QLineEdit* search = nullptr;
            for (QLineEdit* e : window->findChildren<QLineEdit*>())
                if (e->isVisibleTo(window) && e->isClearButtonEnabled()) search = e;
            const auto shown = [&](const QString& word) {
                search->setText(word);
                return page.possibleAffixes(slot).size();
            };
            check(search && shown("Critical") > 0 && shown(QString::fromUtf8(lang::running() == "ru" ? "крит" : "暴击")) > 0,
                  "the possible affixes are found by either language's words");
            if (search) search->clear();
        }
        if (slot == 1) page.pickRevival(slot, page.revivalKeys(slot).value(0));
        for (QPushButton* b : window->findChildren<QPushButton*>())
            if (b->isCheckable()) b->setChecked(true);
        for (QTabBar* tabs : window->findChildren<QTabBar*>()) tabs->setCurrentIndex(0);
        QApplication::processEvents();
        look(*window, "enhancing");
        if (slot == 1) save(*window, "memory_upgrade");
        window->hide();
        QDialog* inventory = page.memoryInventoryDialog(slot);
        inventory->show();
        look(*inventory, "inventory");
        if (slot == 1) save(*inventory, "memory_inventory");
        inventory->hide();
        page.showMemoryCard(slot);
        look(*page.hoverCard(), "memory card");
        if (slot == 1) save(*page.hoverCard(), "hero_card_memory");
        page.wearMemory(slot, 0);
        page.showMemoryCard(slot);
        look(*page.hoverCard(), "empty slot");
    }
    QDialog* change = page.changeHeroDialog();
    change->show();
    look(*change, "Change Hero");
    save(*change, "hero_change");
    delete change;
    lines << QString("     the memories' windows took %1 ms").arg(time.restart());
    check(wrong.empty(), "the memories' windows and Change Hero have nothing in English " + QStringList(wrong.begin(), wrong.end()).join(", "));
    wrong.clear();

    // Sage's Scent Bottles, with an Elixir in the slot and an Ingredient picked.
    copy["skills"]["active"] = nlohmann::json::array({nullptr, {{"name", "Life Tonic"}, {"level", 20}}, {{"name", "Mana Tonic"}, {"level", 20}}, nullptr, nullptr});
    page.chooseTree("Licorice_Note");
    for (const char* name : {"Pungent Stimulant Salt", "Elixir of Immortality", "Licorice Tincture Blend"}) page.clickTrait(name);
    const auto bottles = page.ingredientSlots("basic");
    check(!bottles.empty() && !bottles[0].empty(), "Sage's bottle takes Ingredients");
    if (!bottles.empty()) page.pickIngredient("basic", 0, bottles[0].value(0));
    page.showScentPage(true);
    look(page, "Scent Bottle");
    save(page, "hero_scent");
    check(wrong.empty(), "the Scent Bottles have nothing in English " + QStringList(wrong.begin(), wrong.end()).join(", "));
    page.waitForDps();
    check(!translatedText(copy), "the build the Hero tab edited is in English");
}

// Every line and name of the talent boards and the prisms, whatever points or roll it is shown at.
void checkTalentText(const TalentEditor& editor, const Check& check, QStringList& lines) {
    std::set<QString> left;
    int texts = 0, found = 0;
    const auto text = [&](const QString& english_, const QString& shown) {
        ++texts;
        if (english(shown)) left.insert(english_);
        else ++found;
    };
    const auto plain = [](const nlohmann::json& j) { return QString::fromStdString(j.get<std::string>()); };
    for (const auto& board : editor.talentBoards()) {
        text(plain(board["name"]), lang::name(plain(board["name"])));
        for (const char* part : {"core_talents", "nodes"})
            for (const auto& talent : board.value(part, nlohmann::json::array())) {
                text(plain(talent["name"]), lang::name(plain(talent["name"])));
                for (const auto& mod : talent["mods"]) text(plain(mod), lang::line(plain(mod)));
            }
    }
    const nlohmann::json& prisms = editor.prismData();
    for (const char* part : {"base", "slot3"})
        for (const auto& affix : prisms[part]) text(plain(affix["text"]), prismLine(plain(affix["text"])));
    for (const auto& affix : prisms["slot2"]) text(plain(affix), prismLine(plain(affix)));
    for (const auto& [core, mods] : prisms["replacements"].items()) {
        text(QString::fromStdString(core), lang::name(QString::fromStdString(core)));
        for (const auto& mod : mods) text(plain(mod), lang::line(plain(mod)));
    }
    for (const QString& l : left) lines << "     in English: " + l;
    check(texts > 1500 && left.empty(), QString("talents and prisms: %1 of %2 texts are translated").arg(found).arg(texts));
}

// The Talents tab: the build's own pages, then on a copy every board with its talents' cards, the panel choice, the core
// talents' window and those of the prisms and Inverse Images. Nothing in English, and both builds stay in it.
void checkTalents(MainWindow& w, const nlohmann::json& build, const Check& check, QStringList& lines, const QString& shots) {
    showTab(w, "talents");
    auto* talents = w.findChild<TalentEditor*>();
    check(talents != nullptr, "the Talents tab is there");
    if (!talents) return;
    const auto save = [&](QWidget& widget, const QString& name) {
        QApplication::processEvents();
        if (!shots.isEmpty()) widget.grab().save(QDir(shots).filePath(name + ".png"));
    };
    for (int r = 0; r < 4; ++r) {
        talents->showPage(r);
        checkPage(*talents, QString("the Talents tab, page %1").arg(r + 1), check, true);
        save(w, QString("talents_%1").arg(r + 1));
    }
    const auto* undo = w.findChild<QAction*>("undo");
    check(undo && !undo->isEnabled() && !w.windowTitle().contains('*'), "showing the Talents tab changes nothing in the build");
    checkTalentText(*talents, check, lines);

    std::set<QString> wrong;
    const auto look = [&](const QWidget& widget, const QString& what) {
        for (const QString& t : textsIn(widget, true))
            if (english(t)) wrong.insert(what + ": " + t);
    };
    const auto report = [&](bool good, const QString& what) {
        check(good && wrong.empty(), what + " " + QStringList(wrong.begin(), wrong.end()).join(", "));
        wrong.clear();
    };
    const auto card = []() -> QWidget* {
        for (QWidget* top : QApplication::topLevelWidgets())
            if (top->objectName() == "talentCard" && top->isVisible()) return top;
        return nullptr;
    };
    // The window a click opens, looked at and closed again.
    const auto opened = [&](QAbstractButton* button, const std::function<void(QDialog&)>& with) {
        bool seen = false;
        QTimer::singleShot(0, [&] {
            if (auto* d = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                seen = true;
                with(*d);
                d->close();
            }
        });
        if (button) button->click();
        QApplication::processEvents();
        return seen;
    };

    nlohmann::json copy = build;
    const nlohmann::json& prisms = talents->prismData();
    TalentEditor page(talents->talentBoards(), prisms);
    page.setDpsFunction([](const nlohmann::json& b) { return 1000.0 + static_cast<double>(b["talents"].dump().size()); });
    page.resize(1500, 950);
    page.setBuild(&copy);
    page.show();
    const auto nodes = [&](int r) {
        std::vector<QAbstractButton*> out;
        for (QAbstractButton* b : page.findChildren<QAbstractButton*>())
            if (b->property("col").isValid() && b->property("page").toInt() == r && !b->isHidden()) out.push_back(b);
        return out;
    };
    QElapsedTimer time;
    time.start();
    int cards = 0;
    for (const auto& board : page.talentBoards()) {
        const std::string slug = board["slug"];
        const bool god = slug.find("_of_") != std::string::npos;
        const int r = god ? 0 : 2;
        for (const bool full : {false, true}) {   // no points, then all of them: too many, so with every warning
            nlohmann::json panel = {{"board", slug}, {"core", nlohmann::json::array()}, {"nodes", nlohmann::json::array()}};
            if (full) {
                for (const auto& n : board["nodes"]) panel["nodes"].push_back({n["col"], n["row"], n["max_points"]});
                for (const auto& c : board["core_talents"]) panel["core"].push_back(c["name"]);
            }
            copy["talents"][r] = panel;
            page.setBuild(&copy);
            page.showPage(r);
            QApplication::processEvents();
            const QString name = QString::fromStdString(slug);
            look(page, name);
            for (QAbstractButton* b : nodes(r)) {
                page.showCard(b, false);
                if (const QWidget* shown = card()) {
                    ++cards;
                    look(*shown, name);
                }
                if (!full) continue;
                const QString dps = page.nodeDpsText(r, b->property("col").toInt(), b->property("row").toInt());
                if (english(dps)) wrong.insert(name + ": " + dps);
            }
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            if (!full || (slug != "God_of_Might" && slug != "Lich")) continue;
            save(page, "talents_full_" + name);
            if (QWidget* shown = card()) save(*shown, "talent_card_" + name);
        }
        for (int tier = 0; tier < (god ? 2 : 1); ++tier)
            if (!opened(page.findChild<QPushButton*>(QString("core%1_%2").arg(r).arg(tier)), [&](QDialog& d) {
                    look(d, "core talents");
                    if (slug == "God_of_Might" && tier == 0) save(d, "talents_core");
                }))
                wrong.insert("no core talents' window");
    }
    lines << QString("     the talent boards took %1 ms").arg(time.restart());
    report(cards > 1000, QString("the Talents tab: %1 talent cards on every board, none in English").arg(cards));

    // Another panel for a page, each with its card.
    copy = build;
    page.setBuild(&copy);
    int panels = 0;
    for (int r = 0; r < 4; ++r) {
        page.showPage(r);
        if (auto* reselect = page.findChild<QPushButton*>(QString("reselect%1").arg(r))) reselect->click();
        QApplication::processEvents();
        look(page, "panel choice");
        if (r == 2) save(page, "talents_choice");
        for (QToolButton* b : page.findChildren<QToolButton*>()) {
            if (!b->objectName().startsWith("pick_") || !b->isVisible()) continue;
            QEvent enter(QEvent::Enter);
            QApplication::sendEvent(b, &enter);
            if (const QWidget* shown = card()) {
                ++panels;
                look(*shown, b->objectName());
            }
        }
        if (auto* cancel = page.findChild<QPushButton*>("pickCancel")) cancel->click();
    }
    report(panels > 30, QString("%1 panels to choose, none in English").arg(panels));

    // A prism of every base and of every effect, as crafted, in the inventory and on the tree.
    const auto rolls = [&](PrismDialog& d) {
        for (QComboBox* box : d.findChildren<QComboBox*>())
            for (int i = 0; i < box->count() && box->isEnabled(); ++i) {
                box->setCurrentIndex(i);
                look(d, "prism");
            }
    };
    nlohmann::json made = nlohmann::json::array();
    for (const char* rarity : {"rare", "legendary"})
        for (const auto& base : prisms["base"]) {
            if (std::string(rarity) == "legendary" && base["kind"] == "addition") continue;
            nlohmann::json from = {{"rarity", rarity}, {"base_text", base["text"]}, {"area", "3x3"}, {"slot2_text", prisms["slot2"][made.size() % prisms["slot2"].size()]}};
            for (const auto& s : prisms["slot3"])   // its core talent's mutation, where it has one
                if (base["kind"] == "replacement" && s["text"].get<std::string>().find("[" + base["core"].get<std::string>() + "]") != std::string::npos) from["slot3_text"] = s["text"];
            PrismDialog d(prisms, from);
            made.push_back(d.prism());
            if (base == prisms["base"].back()) {
                d.show();
                look(d, "prism");
                if (std::string(rarity) == "legendary") save(d, "prism_craft");
                rolls(d);
            }
        }
    check(made.size() > 10 && !translatedText(made), QString("%1 crafted prisms are in English").arg(made.size()));
    for (auto& panel : copy["talents"])
        if (panel.is_object()) panel.erase("prism"), panel.erase("inverse");
    copy["prism_inventory"] = made;
    copy["inverse_inventory"] = {{{"name", "Inverse Image"}, {"micro", 49.0}, {"medium", -100.0}, {"legendary", 50.0}}};
    page.setBuild(&copy);
    page.showPage(3);
    QApplication::processEvents();
    const auto preview = [&](const QString& what) {   // the card over each talent while placing
        int seen = 0;
        for (QAbstractButton* b : nodes(3)) {
            QEvent enter(QEvent::Enter);
            QApplication::sendEvent(b, &enter);
            if (const QWidget* shown = card()) {
                ++seen;
                look(*shown, what);
            }
        }
        look(page, what);
        if (QWidget* shown = card()) save(*shown, what);
        return seen;
    };
    const auto button = [&](const char* source) -> QPushButton* {
        for (QPushButton* b : page.findChildren<QPushButton*>())
            if (b->isVisible() && b->property("col").isNull() && b->text() == TalentEditor::tr(source)) return b;
        return nullptr;
    };
    const auto pickFirst = [&](QDialog& d) {
        look(d, "inventory");
        if (auto* install = d.findChild<QPushButton*>("install0")) install->click();
    };
    check(opened(button("Install Prism"), [&](QDialog& d) { save(d, "prism_inventory"); pickFirst(d); }), "the prisms' inventory opens");
    check(preview("prism_placing") > 10, "placing a prism shows what it would cover");
    if (auto* cancel = button("Cancel placing")) cancel->click();
    check(opened(button("Inverse Image"), [&](QDialog& d) { save(d, "inverse_inventory"); pickFirst(d); }), "the Inverse Images' inventory opens");
    check(preview("inverse_placing") > 10, "placing an Inverse Image shows what it would reflect");
    if (auto* cancel = button("Cancel placing")) cancel->click();
    report(true, "the prisms' and Inverse Images' windows have nothing in English");

    // Installed: a refused place first, then the cards of the page's talents under each prism.
    page.installInverse(3, 0, 3, 2);
    look(page, "refused");
    int installed = 0;
    for (std::size_t i = 0; i < made.size(); ++i) {
        copy["prism_inventory"] = nlohmann::json::array({made[i]});
        page.setBuild(&copy);
        if (!page.installPrism(3, 0, 5, 1)) continue;
        ++installed;
        QApplication::processEvents();
        look(page, "installed prism");
        for (QAbstractButton* b : nodes(3)) {
            page.showCard(b, false);
            if (const QWidget* shown = card()) look(*shown, "installed prism");
        }
        for (QWidget* top : QApplication::topLevelWidgets())
            if (top->objectName() == "prismCard" && top->isVisible()) {
                look(*top, "prism card");
                if (i + 1 == made.size()) save(*top, "prism_card");
            }
        opened(page.findChild<QPushButton*>("core3_0"), [&](QDialog& d) { look(d, "core talents under a prism"); });
        if (i + 1 == made.size()) save(page, "talents_prism");
        page.removePrism(3);
    }
    const bool mirrored = page.installInverse(3, 0, 5, 1);
    QApplication::processEvents();
    look(page, "installed Inverse Image");
    for (QAbstractButton* b : nodes(3)) {
        page.showCard(b, false);
        if (const QWidget* shown = card()) look(*shown, "installed Inverse Image");
    }
    save(page, "talents_inverse");
    InverseDialog inverse(nlohmann::json{{"micro", 49.0}});
    inverse.show();
    look(inverse, "Inverse Image");
    save(inverse, "inverse_craft");
    lines << QString("     the panels and prisms took %1 ms, %2 prisms installed").arg(time.elapsed()).arg(installed);
    report(installed > 5 && mirrored, "installed prisms and the Inverse Image have nothing in English");
    page.waitForDps();
    check(!translatedText(copy), "the build the Talents tab edited is in English");
    page.hide();
}

// Every talent a Divinity Slate can take, the core talents' names, Banishment's effects and the slates' own names.
void checkSlateText(const nlohmann::json& data, const Check& check, QStringList& lines) {
    std::set<QString> left;
    int texts = 0;
    const auto text = [&](const std::string& source, const QString& shown) {
        ++texts;
        if (english(shown)) left.insert(QString::fromStdString(source));
    };
    for (const auto& [pool, talents] : data["pools"].items()) {
        if (pool != "Other") text(pool, lang::name(QString::fromStdString(pool)));
        for (const auto& t : talents) {
            const std::string line = t["text"];
            text(line, lang::text(QString::fromStdString(line)));
            if (t["kind"] == "core") text(t["name"], lang::name(QString::fromStdString(t["name"])));
        }
    }
    for (const auto& [effect, talents] : data["banishment_effects"].items()) {
        text(effect, lang::name(QString::fromStdString("Effect: " + effect)));
        for (const auto& line : talents) text(line, lang::text(QString::fromStdString(line)));
    }
    for (const char* name : {"Divinity Slate", "Nether King's Divinity", "Nether King's Divinity: Judgment", "Nether King's Divinity: Contamination",
                             "Nether King's Divinity: Banishment", "God of Machines's Divinity (T)", "Goddess of Hunting's Divinity (2x2)",
                             "Fallen Starlight (Lv93)", "Custom slate"})
        text(name, slateShown(name).remove(QRegularExpression("\\(.*\\)")));
    for (const QString& l : left) lines << "     in English: " + l;
    // Russian: Banishment's Spell Burst effect, whose lines run into each other there (languages.py).
    check(texts > 1200 && left.size() <= (lang::running() == "ru" ? 2u : 0u), QString("slates: %1 of %2 texts are translated").arg(texts - static_cast<int>(left.size())).arg(texts));
    check(slateShown("My own slate") == "My own slate", "a slate's own name stays as it was typed");
}

// The Slates tab: the build's own board and inventory, then on a copy every kind of slate with its card, menu and crafting
// window, Add Slate, each Nether King's Divinity acting on a board, the warnings and Optimize board's report.
void checkSlates(MainWindow& w, const nlohmann::json& build, const Check& check, QStringList& lines, const QString& shots) {
    showTab(w, "slates");
    auto* slates = w.findChild<SlateEditor*>();
    check(slates != nullptr, "the Slates tab is there");
    if (!slates) return;
    const auto save = [&](QWidget& widget, const QString& name) {
        QApplication::processEvents();
        for (int i = 0; i < 250; ++i) {   // until the DPS strip has its figures
            const auto strips = widget.findChildren<DpsStrip*>();
            if (std::none_of(strips.begin(), strips.end(), [](const DpsStrip* s) { return s->shown().visible && s->shown().pending; })) break;
            QThread::msleep(20);
            QApplication::processEvents();
        }
        QApplication::processEvents();   // labels a finished DPS run changed are laid out again
        if (!shots.isEmpty()) widget.grab().save(QDir(shots).filePath(name + ".png"));
    };
    checkPage(*slates, "the Slates tab", check, true);
    save(w, "slates");
    const auto* undo = w.findChild<QAction*>("undo");
    check(undo && !undo->isEnabled() && !w.windowTitle().contains('*'), "showing the Slates tab changes nothing in the build");
    const nlohmann::json& data = slates->slateData();
    checkSlateText(data, check, lines);

    QElapsedTimer time;
    time.start();
    std::set<QString> wrong;
    const auto say = [&](const QString& text, const QString& what) {
        if (english(text)) wrong.insert(what + ": " + text);
    };
    const auto look = [&](const QWidget& widget, const QString& what) {
        for (const QString& t : textsIn(widget, true)) say(t, what);
    };
    const auto report = [&](bool good, const QString& what) {
        check(good && wrong.empty(), what + " " + QStringList(wrong.begin(), wrong.end()).join(", "));
        wrong.clear();
    };
    const auto readCard = [&](const ItemCard& card, const QString& what) {
        QStringList texts = QStringList{card.name, card.typeLine} + card.notes;
        for (const auto& [section, heading] : card.headings) texts << heading;
        for (const auto& row : card.rows) texts << row.text;
        for (const QString& t : texts) say(t, what);
    };
    nlohmann::json copy = build;
    copy["slates"] = nlohmann::json::array();
    SlateEditor page(data);
    page.setDpsFunction([](const nlohmann::json& b) { return 1000.0 + static_cast<double>(std::hash<std::string>{}(b["slates"].dump()) % 500); });
    page.resize(1500, 950);
    page.setBuild(&copy);
    page.show();
    // Add Slate, every kind in it.
    int kinds = 0;
    if (QDialog* add = page.addSlateDialog()) {
        add->show();
        auto* types = add->findChild<QListWidget*>("slateTypes");
        for (int i = 0; types && i < types->count(); ++i, ++kinds) {
            types->setCurrentRow(i);
            look(*add, "Add Slate");
            if (i == 0 || i + 1 == types->count()) save(*add, QString("slate_add_%1").arg(i == 0 ? "god" : "king"));
        }
        add->close();
    }
    report(kinds == 9, QString("Add Slate: %1 kinds, none in English").arg(kinds));

    // Each kind: its crafting window with every slot's talents, filled, its card and its menu.
    const std::vector<std::pair<std::string, std::string>> made = {{"god", ""}, {"Pedigree of Gods", ""}, {"Fallen Starlight", ""}, {"A Corner of Divinity", ""},
        {"Sparks of Moth Fire", "Left"}, {"When Sparks Set the Prairie Ablaze", ""}, {"Space Rift", "Right"}, {"Residence of Stars", ""},
        {"Nether King's Divinity", "Judgment"}, {"Nether King's Divinity", "Contamination"}, {"Nether King's Divinity", "Banishment"}};
    const auto menuOf = [&](int index) {
        bool seen = false;
        QTimer::singleShot(0, [&] {
            if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
                seen = true;
                for (const QMenu* m : QList<QMenu*>{menu} + menu->findChildren<QMenu*>())
                    for (const QAction* a : m->actions()) say(a->text(), "menu");
                if (index == 0) save(*menu, "slate_menu");
                menu->close();
            }
        });
        for (ItemTile* tile : page.findChildren<ItemTile*>())
            if (tile->id() == index + 1) emit tile->menuRequested(page.mapToGlobal(QPoint(50, 50)));
        QApplication::processEvents();
        return seen;
    };
    int offered = 0, menus = 0;
    for (const auto& [type, variant] : made) {
        page.addSlate(page.newSlate(type, "God of Machines", "Box", variant));
        const int index = static_cast<int>(copy["slates"].size()) - 1;
        const QString what = QString::fromStdString(type + " " + variant);
        menus += menuOf(index);
        page.openCrafter();
        QDialog* window = page.crafterForTest();
        if (!window || !window->isVisible()) {   // a copying slate has none
            readCard(page.slateCard(index), what);
            continue;
        }
        QStringList slots_ = page.craftSlotsForTest();
        for (int i = 0; i < slots_.size(); ++i) {
            page.craftSelectForTest(i);
            look(*window, what);
            const QStringList options = page.craftOptionsForTest();
            offered += static_cast<int>(options.size());
            if (i == 2) save(*window, "slate_craft_" + QString::fromStdString(type).left(6) + QString::fromStdString(variant));
            if (!options.isEmpty()) page.craftPickForTest(options[std::min<qsizetype>(i * 7, options.size() - 1)]);
        }
        look(*window, what);
        page.craftSelectForTest(0);
        page.craftSearchForTest(QString::fromUtf8(lang::running() == "ru" ? "урон" : "伤害"));
        const bool byWord = !page.craftOptionsForTest().isEmpty();
        page.craftSearchForTest("damage");
        if (type == "god" && (!byWord || page.craftOptionsForTest().isEmpty())) wrong.insert("the talent search takes both languages");
        page.craftSearchForTest({});
        window->close();
        readCard(page.slateCard(index), what);
    }
    report(offered > 1500 && menus == static_cast<int>(made.size()), QString("slate crafting: %1 talents offered, %2 menus, none in English").arg(offered).arg(menus));
    look(page, "inventory");
    save(page, "slates_inventory");
    // A word of the other language finds a slate in the inventory.
    auto* search = page.findChild<QLineEdit*>();
    for (const QString& word : {slateShown("Space Rift"), QString("Space Rift")}) {
        search->setText(word);
        check(page.inventoryForTest().contains("Space Rift"), "the slate inventory's search finds " + word);
    }
    search->clear();
    lines << QString("     the slates' windows took %1 ms").arg(time.restart());

    // Each Nether King's Divinity on a board with others round it, inscribed or not; every one of its talents on its card.
    const nlohmann::json all = copy["slates"];
    int cards = 0, placed = 0;
    for (std::size_t king = 8; king < all.size(); ++king) {
        copy["slates"] = nlohmann::json::array({all[king]});
        page.setBuild(&copy);
        page.slateAction(0, "Place on the board");
        for (const int k : {0, 2, 3, 1, 4, 5, 6, 7}) {
            page.addSlate(all[static_cast<std::size_t>(k)]);
            placed += page.slateAction(static_cast<int>(copy["slates"].size()) - 1, "Place on the board");
        }
        QApplication::processEvents();
        look(page, "board");
        save(page, QString("slates_board_%1").arg(king - 7));
        for (int i = 0; i < static_cast<int>(copy["slates"].size()); ++i, ++cards) {
            readCard(page.slateCard(i, {-1, -1}, true), "board card");
            page.slateTooltip(i);
        }
        for (int c = 0; c < 6; ++c)
            for (int r = 0; r < 6; ++r)
                if (page.slateAtCell(c, r) == 0) readCard(page.slateCard(0, {c, r}, false, true), "a cell of it");
        const nlohmann::json board = copy;
        for (const auto& talent : data["pools"]["Nether King"])
            for (const char* key : {"fixed", "branded"}) {
                auto& texts = copy["slates"][0][key];
                if (texts.empty()) continue;
                texts[0] = talent["text"];
                page.setBuild(&copy);
                readCard(page.slateCard(0), "Nether King talent");
                ++cards;
            }
        for (const auto& [effect, talents] : data["banishment_effects"].items()) {
            if (english(lang::text(QString::fromStdString(talents[0])))) continue;   // checkSlateText lists it
            copy["slates"][0]["effect"] = effect;
            page.setBuild(&copy);
            readCard(page.slateCard(0), "Banishment");
        }
        copy["slates"][0]["branded"].erase(0);   // not all inscribed
        page.setBuild(&copy);
        readCard(page.slateCard(0), "not inscribed");
        copy = board;
        page.setBuild(&copy);
    }
    report(cards > 300 && placed > 5, QString("the Nether King's boards: %1 cards, %2 slates placed, none in English").arg(cards).arg(placed));

    // What is refused and warned of: overlaps, slates past the cap, twice the same talent, a lone copier, mods too many.
    copy["slates"] = nlohmann::json::array();
    page.setBuild(&copy);
    for (int i = 0; i < 2; ++i) {
        page.addSlate(all[0]);
        page.placeSlate(i, {2, 1});
    }
    page.addSlate(all[1]);
    page.placeSlate(2, {5, 0});
    look(page, "warnings");
    readCard(page.slateCard(1), "not counted");
    copy["slates"] = nlohmann::json::array({all[7], all[5], all[4], all[6], all[2], all[2]});
    for (int i = 0; i < 6; ++i) copy["slates"][i]["cell"] = {i % 3 * 2, i};
    const nlohmann::json talent = {{"kind", "legendary"}, {"text", "+9% damage(Max Active Divinity: 1)"}, {"name", ""}};
    copy["slates"][4]["lines"] = copy["slates"][5]["lines"] = {"+2 Max Spell Burst(Max Active Divinity: 1)"};
    for (int i = 0; i < 6; ++i) copy["slates"][4]["mods"].push_back(talent);
    copy["slates"][4]["mods"].push_back({{"kind", "core"}, {"text", ""}, {"name", ""}});
    for (const QString& p : SlateEditor::problems(copy)) say(p, "warning");
    const int warned = static_cast<int>(SlateEditor::problems(copy).size());
    report(warned >= 6, QString("%1 warnings, none in English").arg(warned));

    copy["slates"] = nlohmann::json::array({all[0], all[3]});
    page.setBuild(&copy);
    for (int i = 0; i < 2; ++i) page.slateAction(i, "Place on the board");
    const auto best = page.optimizeBoard(false);
    for (const QString& step : best.steps) say(step, "optimize");
    for (const auto& p : page.placements(0)) say(p.text, "placement");
    page.waitForDps();
    if (const auto note = page.inventoryDpsNote(0)) say(*note, "inventory DPS");
    page.waitForDps();
    report(best.tried > 5, QString("Optimize board: %1 moves tried, none in English").arg(best.tried));
    check(!translatedText(copy) && !translatedText(all), "the build the Slates tab edited is in English");
    lines << QString("     the slate boards took %1 ms").arg(time.elapsed());
    page.hide();
}

// Every Pactspirit's name, nodes and major node at each level, and every Fate.
void checkPactText(const nlohmann::json& pacts, const nlohmann::json& fates, const Check& check, QStringList& lines) {
    std::set<QString> left;
    int texts = 0;
    const auto name = [&](const std::string& source) {
        ++texts;
        if (english(lang::name(QString::fromStdString(source)))) left.insert(QString::fromStdString(source));
    };
    const auto line = [&](const std::string& source) {
        ++texts;
        if (english(lang::text(QString::fromStdString(source)))) left.insert(QString::fromStdString(source));
    };
    for (const auto& [key, pact] : pacts.items()) {
        if (pact["type"] == "Drop") continue;   // not offered; the game leaves a node's text out on some
        name(key);
        for (const auto& [level, texts_] : pact["levels"].items())
            for (const auto& l : texts_) line(l);
        for (const auto& node : pact["nodes"]) {
            if (node["ring"] == "Destiny") continue;   // the empty Fate slots
            name(node["name"]);
            for (const auto& l : node["lines"]) line(l);
        }
    }
    for (const auto& fate : fates) {
        name(fate["name"]);
        for (const auto& l : fate["lines"]) line(l);
    }
    for (const QString& l : left) lines << "     in English: " + l;
    check(texts > 2000 && left.empty(), QString("Pactspirits and Fates: %1 of %2 texts are translated").arg(texts - static_cast<int>(left.size())).arg(texts));
}

// The Pactspirits tab: the build's own page, then on a copy every Pactspirit on a portrait, every Fate in a slot, every
// Undetermined Fate, each place's panel and hover card, the inventories' searches and the warnings.
void checkPacts(MainWindow& w, const nlohmann::json& build, const Check& check, QStringList& lines, const QString& shots) {
    showTab(w, "pactspirits");
    auto* pacts = w.findChild<PactEditor*>();
    check(pacts != nullptr, "the Pactspirits tab is there");
    if (!pacts) return;
    const auto save = [&](QWidget& widget, const QString& name) {
        QApplication::processEvents();
        QApplication::processEvents();   // labels a finished DPS run changed are laid out again
        if (!shots.isEmpty()) widget.grab().save(QDir(shots).filePath(name + ".png"));
    };
    checkPage(*pacts, "the Pactspirits tab", check, true);
    save(w, "pacts");
    const auto* undo = w.findChild<QAction*>("undo");
    check(undo && !undo->isEnabled() && !w.windowTitle().contains('*'), "showing the Pactspirits tab changes nothing in the build");
    const nlohmann::json& data = pacts->pactData();
    const nlohmann::json& fates = pacts->fateData();
    checkPactText(data, fates, check, lines);

    QElapsedTimer time;
    time.start();
    std::set<QString> wrong;
    const auto look = [&](const QStringList& texts, const QString& what) {
        for (const QString& t : texts)
            if (english(t)) wrong.insert(what + ": " + t);
    };
    const auto report = [&](bool good, const QString& what) {
        check(good && wrong.empty(), what + " " + QStringList(wrong.begin(), wrong.end()).join(", "));
        wrong.clear();
    };
    nlohmann::json copy = build;
    copy["pactspirits"] = nlohmann::json::array();
    PactEditor page(data, fates);
    page.setDpsFunction([](const nlohmann::json& b) { return 1000.0 + static_cast<double>(b["pactspirits"].dump().size()); });
    page.resize(1500, 950);
    page.setBuild(&copy);
    page.show();
    QApplication::processEvents();
    look(textsIn(page, true), "no Pactspirit");
    look(page.boardTexts(), "empty board");
    save(page, "pacts_empty");
    using Part = PactEditor::Part;
    const std::vector<std::pair<Part, int>> places = {{Part::Portrait, 0}, {Part::Major, 0}, {Part::Node, 0}, {Part::Node, 5}, {Part::Node, 6}, {Part::Node, 8},
                                                      {Part::Undetermined, 0}, {Part::Extra, 0}, {Part::Extra, 1}, {Part::Extra, 2}};
    const auto everyPlace = [&](const QString& what) {
        for (const auto& [part, index] : places) {
            page.select({0, part, index});
            look(textsIn(page, true), what);
            look({page.placeDpsText({0, part, index}), page.fateDpsText("Micro Fate: Armor"), page.fateDpsText({}), page.pactDpsText("Red Umbrella"),
                  page.levelDpsText(2)}, what);
        }
        look(page.boardTexts(), what);
    };
    // Every battle Pactspirit, three to a page, by a click in the inventory; then every place on some.
    auto* list = page.findChild<QListWidget*>("pactInventory");
    int put = 0;
    const auto tilesOf = [](const QListWidget* l) {   // as they are now: the inventories sort themselves by DPS meanwhile
        std::vector<QListWidgetItem*> out;
        for (int i = 0; l && i < l->count(); ++i) out.push_back(l->item(i));
        return out;
    };
    const std::vector<QListWidgetItem*> pactTiles = tilesOf(list);
    for (int i = 0; i < static_cast<int>(pactTiles.size()); ++i) {
        page.select({i % 3, Part::Portrait, 0});
        emit list->itemClicked(pactTiles[i]);
        look(page.boardTexts(), "board");
        if (i % 12 == 0) everyPlace("place");
        ++put;
    }
    save(page, "pacts_board");
    report(put > 100, QString("%1 Pactspirits on the page, none in English").arg(put));
    lines << QString("     the Pactspirits took %1 ms").arg(time.restart());

    // An Undetermined Fate of each kind with its slots, and every Fate through a slot that takes it.
    auto* variants = page.findChild<QListWidget*>("undetermined");
    auto* fateList = page.findChild<QListWidget*>("fateInventory");
    int kinds = 0, filled = 0;
    for (int v = 1; variants && v < variants->count(); ++v, ++kinds) {
        page.select({0, Part::Undetermined, 0});
        for (int i = 0; i < variants->count(); ++i)   // they stand by DPS
            if (variants->item(i)->data(Qt::UserRole).toString() == tob::pact::kVariants[v - 1].name) {
                emit variants->itemClicked(variants->item(i));
                break;
            }
        look(textsIn(page, true), "Undetermined Fate");
        look(page.boardTexts(), "Undetermined Fate");
        if (v + 1 == variants->count()) save(page, "pacts_undetermined");
    }
    for (const int node : {0, 6}) {
        page.select({0, Part::Node, node});
        const std::vector<QListWidgetItem*> tiles = tilesOf(fateList);
        for (int i = 0; i < static_cast<int>(tiles.size()); ++i) {
            page.select({0, Part::Node, node});
            emit fateList->itemClicked(tiles[i]);
            look(textsIn(page, true), "Fate");
            look(page.boardTexts(), "Fate");
            ++filled;
            if (i == 3) save(page, node == 0 ? "pacts_micro" : "pacts_medium");
        }
    }
    page.select({0, Part::Extra, 0});
    if (fateList && fateList->count() > 0) emit fateList->itemClicked(fateList->item(0));
    everyPlace("filled");
    report(kinds == static_cast<int>(std::size(tob::pact::kVariants)) && filled > 150, QString("%1 Undetermined Fates and %2 Fates, none in English").arg(kinds).arg(filled));

    // Nodes switched off, too many Fates, one Pactspirit twice and a lone Dual Kismet.
    page.toggleActive({0, Part::Node, 4});
    everyPlace("switched off");
    save(page, "pacts_off");
    for (int n = 0; n < 6; ++n)
        for (int p = 0; p < 3; ++p) copy["pactspirits"][p]["fates"][std::to_string(n)] = {{"name", "Micro Fate: Armor"}};
    for (int n = 6; n < 9; ++n)
        for (int p = 0; p < 3; ++p) copy["pactspirits"][p]["fates"][std::to_string(n)] = {{"name", p + n == 6 ? "Dual Kismet: Banshee" : "Medium Fate: Armor"}};
    copy["pactspirits"][1]["name"] = copy["pactspirits"][2]["name"];
    copy["pactspirits"][0].erase("active");
    page.setBuild(&copy);
    const QStringList warnings = PactEditor::problems(copy, fates);
    look(warnings, "warning");
    look(page.boardTexts(), "warnings");
    report(warnings.size() >= 4, QString("%1 warnings, none in English").arg(warnings.size()));

    // Both inventories are searched in either language.
    const auto shown = [](const QListWidget& l) {
        int n = 0;
        for (int i = 0; i < l.count(); ++i) n += !l.item(i)->isHidden();
        return n;
    };
    const QString word = QString::fromUtf8(lang::running() == "ru" ? "крит" : "暴击");
    for (const auto& [box, tiles, pick] : {std::tuple{"pactSearch", list, Part::Portrait}, std::tuple{"fateSearch", fateList, Part::Node}}) {
        page.select({0, pick, 0});
        auto* search = page.findChild<QLineEdit*>(box);
        search->setText(word);
        const int other = shown(*tiles);
        search->setText("critical");
        const int en = shown(*tiles);
        search->clear();
        check(other > 0 && en > 0 && en < tiles->count(), QString("%1 finds %2 by the translated word, %3 by the English one").arg(box).arg(other).arg(en));
    }
    page.waitForDps();
    check(!translatedText(copy), "the build the Pactspirits tab edited is in English");
    lines << QString("     the Fates took %1 ms").arg(time.elapsed());
    page.hide();
}

// Every letter, Tartarus skill, support and tempered mod.
void checkFollowerText(const nlohmann::json& followers, const nlohmann::json& skills, const Check& check, QStringList& lines) {
    std::set<QString> left;
    int texts = 0;
    const auto look = [&](const std::string& source, QString (*shown)(const QString&)) {
        ++texts;
        if (english(shown(QString::fromStdString(source)))) left.insert(QString::fromStdString(source));
    };
    for (const auto& letter : followers["letters"]) {
        look(letter["title"], lang::name);
        look(letter["type"], lang::skill);
        for (const auto& l : letter["lines"]) look(l, lang::text);
    }
    for (const auto& [skill, pools] : followers["mods"].items()) {
        look(skill, lang::skill);
        for (const auto& block : skills[skill]["description"])
            for (const auto& l : block) look(l, lang::text);
        for (const char* pool : {"drop", "temper"})
            for (const auto& mod : pools[pool]) {
                look(mod["name"], lang::name);
                for (const auto& l : mod["lines"]) look(l, lang::text);
            }
    }
    for (const QString& l : left) lines << "     in English: " + l;
    check(texts > 2000 && left.empty(), QString("followers: %1 of %2 texts are translated").arg(texts - static_cast<int>(left.size())).arg(texts));
}

// The Follower tab: every follower, every Tartarus skill with its supports, the windows and the warnings.
void checkFollower(MainWindow& w, const nlohmann::json& build, const Check& check, QStringList& lines, const QString& shots) {
    showTab(w, "follower");
    auto* tab = w.findChild<FollowerEditor*>();
    check(tab != nullptr, "the Follower tab is there");
    if (!tab) return;
    const auto save = [&](QWidget& widget, const QString& name) {
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);   // the skill before
        QApplication::processEvents();
        QApplication::processEvents();
        if (!shots.isEmpty()) widget.grab().save(QDir(shots).filePath(name + ".png"));
    };
    checkPage(*tab, "the Follower tab", check, true);
    save(w, "follower");
    const auto* undo = w.findChild<QAction*>("undo");
    check(undo && !undo->isEnabled() && !w.windowTitle().contains('*'), "showing the Follower tab changes nothing in the build");
    const nlohmann::json& data = tab->followerData();
    const nlohmann::json& skills = tab->skillData();
    checkFollowerText(data, skills, check, lines);

    QElapsedTimer time;
    time.start();
    std::set<QString> wrong;
    const auto look = [&](const QStringList& texts, const QString& what) {
        for (const QString& t : texts)
            if (english(t)) wrong.insert(what + ": " + t);
    };
    const auto report = [&](bool good, const QString& what) {
        check(good && wrong.empty(), what + " " + QStringList(wrong.begin(), wrong.end()).join(", "));
        wrong.clear();
    };
    nlohmann::json copy = build;
    copy["follower"] = nlohmann::json::object();
    FollowerEditor page(data, skills);
    page.resize(1300, 950);
    page.setBuild(&copy);
    page.show();
    look(textsIn(page, true), "no follower");
    save(page, "follower_none");
    const auto& letters = data["letters"];
    int followers = 0, equipped = 0, mods = 0;
    std::set<std::string> done;
    for (std::size_t i = 0; i < letters.size(); ++i, ++followers) {
        const auto& pool = letters[i]["skills"];
        page.chooseFollower(static_cast<int>(i), pool.empty() ? QString() : QString::fromStdString(pool[i % pool.size()]));
        look(textsIn(page, false), "follower");   // the affixes' window too
        if (letters[i].value("slots", 0) < 1 || !done.insert(letters[i]["type"]).second) continue;
        // One follower of each type tries every skill that fits it.
        page.openSlot(1);
        for (const FollowerEditor::Choice& c : page.tartarusChoices()) {
            look({c.why}, "why not");
            if (!c.why.isEmpty() || !c.name.endsWith(" III")) continue;   // every line is looked at above
            page.equip(c.name);
            const auto& pools = data["mods"][c.name.toStdString()];
            for (const auto& [which, list] : {std::pair{0, "drop"}, std::pair{2, "temper"}})
                if (!pools[list].empty()) page.pickMod(which, QString::fromStdString(pools[list][0]["name"])), ++mods;
            page.showSkillCard(1);
            look(textsIn(page, false), "skill");
            if (equipped++ == 3) {
                save(page, "follower_skills");
                save(*page.skillCard(), "follower_card");
            }
            page.hideSkillCard();
            QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);   // the rows and hexes of the skill before
        }
        if (letters[i].value("slots", 0) > 1) {
            page.openSlot(2);
            for (const FollowerEditor::Choice& c : page.tartarusChoices()) look({c.why}, "why not");
        }
    }
    report(followers == 32 && equipped > 50 && mods > 100, QString("%1 followers, %2 skills and %3 mods, none in English").arg(followers).arg(equipped).arg(mods));

    // Change Follower, the affixes that reach you, the messages.
    std::unique_ptr<QDialog> change(page.changeFollowerDialog());
    change->show();
    for (const QLineEdit* box : change->findChildren<QLineEdit*>()) look({box->placeholderText()}, "Change Follower");
    look(textsIn(*change, true), "Change Follower");
    save(*change, "follower_change");
    change.reset();
    for (auto* dialog : page.findChildren<QDialog*>())
        if (dialog->findChild<QPlainTextEdit*>()) {
            dialog->show();
            look({dialog->windowTitle()}, "affixes");
            look(textsIn(*dialog, true), "affixes");
            save(*dialog, "follower_affixes");
            dialog->hide();
        }
    page.openSlot(-1);
    look({page.importSkill({{"name", "Tartarus: Blink I"}})}, "import");
    page.openSlot(0);
    look({page.importSkill({{"name", "Tartarus: Blink I"}})}, "import");
    copy["follower"]["skills"] = {{{"name", "Tartarus: Black Hole I"}}, {{"name", "Tartarus: Leap Attack I"}}, {{"name", "Tartarus: Blink I"}}};
    const QStringList warnings = FollowerEditor::problems(copy, data, skills);
    look(warnings, "warning");
    // The Tartarus skills are searched in either language.
    page.openSlot(1);
    const QString word = QString::fromUtf8(lang::running() == "ru" ? "черная дыра" : "黑洞");
    page.searchTartarus(word);
    const auto other = page.tartarusChoices().size();
    page.searchTartarus("black hole");
    const auto en = page.tartarusChoices().size();
    page.searchTartarus({});
    report(warnings.size() >= 2 && en > 0 && other >= en, QString("Change Follower, the affixes and %1 warnings, none in English; %2 skills found by the translated word, %3 by the English one")
                                                              .arg(warnings.size()).arg(other).arg(en));
    check(!translatedText(copy), "the build the Follower tab edited is in English");
    lines << QString("     the followers took %1 ms").arg(time.elapsed());
    page.hide();
}

// The words of every Config name: the table's, and those only a game line brings (worded from the name).
void checkConfigNames(const Check& check, QStringList& lines) {
    std::set<std::string> flags, vars;
    for (QString line : lang::knownLines())
        for (const tob::Mod& m : tob::parseModLine(line.replace('#', '3').toStdString()).mods) {
            for (const tob::Condition& c : m.conditions) {
                if (!c.flag.empty()) flags.insert(c.flag);
                if (!c.var.empty()) vars.insert(c.var);
            }
            if (m.per) vars.insert(m.per->var);
        }
    for (const std::string& name : configNames()) flags.insert(name);
    std::set<QString> left;
    int names = 0;
    for (const auto& [list, isFlag] : {std::pair{&flags, true}, std::pair{&vars, false}})
        for (const std::string& name : *list) {
            if (configNameIsInternal(name, isFlag) || name.find(" + ") != std::string::npos) continue;
            ++names;
            const QString label = describeConfig(name, isFlag).label;
            if (english(configLabelShown(name, label))) left.insert(label);
        }
    // A few are pieces of a sentence the parser took whole ("... source:hero trait"): no words for those.
    for (const QString& l : left) lines << "     in English: " + l;
    check(names > 250 && left.size() <= 12, QString("Config: the words of %1 of %2 options are translated").arg(names - static_cast<int>(left.size())).arg(names));
}

// The Config tab with all its options, one pointed at, Custom modifiers and the Position box.
void checkConfig(MainWindow& w, const Check& check, QStringList& lines, const QString& shots) {
    showTab(w, "config");
    auto* page = w.findChild<ConfigPage*>();
    auto* showAll = page ? page->findChild<QPushButton*>("showAll") : nullptr;
    auto* search = page ? page->findChild<QLineEdit*>("configSearch") : nullptr;
    auto* hoverLine = page ? page->findChild<QLabel*>("hoverLine") : nullptr;
    check(showAll && search && hoverLine, "the Config tab is there");
    if (!showAll || !search || !hoverLine) return;
    const auto wait = [](const std::function<bool()>& done) {
        for (int i = 0; i < 400 && !done(); ++i) {
            QThread::msleep(20);
            QApplication::processEvents();
        }
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QApplication::processEvents();
    };
    const auto save = [&](const QString& name) {
        if (!shots.isEmpty()) w.grab().save(QDir(shots).filePath(name + ".png"));
    };
    wait([&] { return !page->relevanceBusy(); });
    checkPage(*page, "the Config tab", check, true);
    save("config");
    const auto* undo = w.findChild<QAction*>("undo");
    check(undo && !undo->isEnabled() && !w.windowTitle().contains('*'), "showing the Config tab changes nothing in the build");
    checkConfigNames(check, lines);
    showAll->setChecked(true);
    wait([] { return true; });
    checkPage(*page, "Show all configurations", check, true, 100);

    // Each row pointed at: the switch's or value's what-ifs (the first ones wait for their DPS).
    std::set<QString> wrong;
    int rows = 0;
    for (ConfigRow* row : page->findChildren<ConfigRow*>()) {
        if (row->isHidden()) continue;
        QEnterEvent enter(QPointF(5, 5), QPointF(5, 5), QPointF(5, 5));
        QApplication::sendEvent(row, &enter);
        if (rows < 3) wait([&] { return !hoverLine->text().contains(QString::fromUtf8("…")); });
        if (rows == 2) save("config_all");
        if (english(hoverLine->text())) wrong.insert(hoverLine->text());
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(row, &leave);
        ++rows;
    }
    check(rows > 60 && wrong.empty(), QString("%1 options pointed at, none in English ").arg(rows) + QStringList(wrong.begin(), wrong.end()).join(", "));

    // Either language's words find an option; the boxes below too.
    const auto shown = [&](const QString& text) {
        search->setText(text);
        return page->shownNames().size();
    };
    const bool ru = lang::running() == "ru";
    const auto other = shown(QString::fromUtf8(ru ? "враг" : "敌人")), en = shown("enemy");
    const bool position = (shown(QString::fromUtf8(ru ? "позиция" : "位置")), page->positionBox()->isVisibleTo(page));
    shown({});
    check(other > 0 && en > 0 && position, QString("the search finds %1 options by the translated word, %2 by the English one, and the Position box").arg(other).arg(en));
    showAll->setChecked(false);

    // Custom modifiers: a line that counts, a comment and one no rule reads; and where you stand, set.
    page->extraLines()->setPlainText("+50% additional damage\n# note\nno such affix");
    emit page->positionBox()->edited(PlayerPosition{3.0});
    wait([&] { return !page->parsedLinesBusy() && page->parsedLinesShown().join(' ').contains("| +"); });
    checkPage(*page, "Custom modifiers and Position", check, true);
    check(page->parsedLinesShown().size() == 3, "each Custom modifier line says what it gives: " + page->parsedLinesShown().join("; "));
    save("config_lines");
}

} // namespace

// The run's middle parts: the tabs with a build of their own to go through, two in each (TOB_UITEST_LANGUAGE=tabs: Hero and
// Talents, =slates: Slates and Pactspirits, =follower: Follower and Config).
void windowcheck::languageTabs(MainWindow& w, const Check& check, QStringList& lines) {
    check(lang::running() == qEnvironmentVariable("TOB_LANG") && !lang::english(), "the app runs in the language asked for: " + lang::running());
    const QString dir = qEnvironmentVariable("TOB_LANGUAGE_SHOT");   // as in language()
    const nlohmann::json build = openedBuild();
    if (!dir.isEmpty()) useRealFonts(w);
    const QString part = qEnvironmentVariable("TOB_UITEST_LANGUAGE");
    if (part == "slates") {
        checkSlates(w, build, check, lines, dir);
        checkPacts(w, build, check, lines, dir);
    } else if (part == "follower") {
        checkFollower(w, build, check, lines, dir);
        checkConfig(w, check, lines, dir);   // last: it edits the open build
    } else {
        checkHero(w, build, check, lines, dir);
        checkTalents(w, build, check, lines, dir);
    }
}

void windowcheck::language(MainWindow& w, const Check& check, QStringList& lines) {
    const auto& offered = lang::all();
    const int now = static_cast<int>(std::find_if(offered.begin(), offered.end(), [](const lang::Language& l) { return l.code == lang::running(); }) - offered.begin());
    check(lang::running() == qEnvironmentVariable("TOB_LANG") && !lang::english(), "the app runs in the language asked for: " + lang::running());
    checkLines(check);

    // Open and Save as: the window's own words, on a folder with no builds.
    const QString noBuilds = QDir(qEnvironmentVariable("TOB_SETTINGS_DIR")).filePath("none");
    QDir().mkpath(noBuilds + "/1");
    for (const auto mode : {BuildBrowser::Mode::Open, BuildBrowser::Mode::Save}) {
        using Kind = BuildBrowser::Place::Kind;
        BuildBrowser browser(mode, {{Kind::Mine, noBuilds}, {Kind::Examples, noBuilds}, {Kind::Backups, noBuilds}}, {}, {}, &w);
        browser.show();
        checkPage(browser, mode == BuildBrowser::Mode::Open ? "Open" : "Save as", check);
        if (const QString dir = qEnvironmentVariable("TOB_LANGUAGE_SHOT"); !dir.isEmpty())
            browser.grab().save(QDir(dir).filePath(mode == BuildBrowser::Mode::Open ? "open.png" : "save.png"));
    }

    // The Settings window.
    setting(w, "settingLanguageRestart");
    auto* dialog = w.findChild<SettingsDialog*>();
    auto* language = dialog ? dialog->findChild<QComboBox*>("settingLanguage") : nullptr;
    auto* restart = dialog ? dialog->findChild<QWidget*>("settingLanguageRestart") : nullptr;
    auto* gear = w.findChild<GearEditor*>();
    check(language && restart && gear, "the language setting and the Gear tab are there");
    if (!language || !restart || !gear) return;
    checkPage(*dialog, "Settings", check);
    check(language->itemText(now).contains("draft") && !language->itemText(0).contains("draft"), "the language is marked as a draft: " + language->itemText(now));
    if (auto* suggest = setting(w, "settingSuggestWording")) {
        suggest->click();
        auto* report = dialog->findChild<QDialog*>("translationDialog");
        check(report && report->isVisible(), "Suggest a better translation opens its window");
        if (report) {
            checkPage(*report, "the suggestion window", check);
            checkTranslationReport(*report, check);
            if (const QString shots = qEnvironmentVariable("TOB_LANGUAGE_SHOT"); !shots.isEmpty()) report->setObjectName("translationShot");
            else report->close();
        }
    } else check(false, "Settings has Suggest a better translation");
    language->setCurrentIndex(now);
    check(lang::saved() == lang::running() && restart->parentWidget()->isHidden(), "picking the running language asks for no restart");
    language->setCurrentIndex(0);
    check(lang::saved() == "en" && !restart->parentWidget()->isHidden(), "another one is kept and offers a restart");

    // The Gear tab: its own words, then every item's name and card.
    showTab(w, "gear");
    std::set<QString> missing;
    int rows = 0, found = 0, items = 0;
    for (ItemTile* tile : gear->findChildren<ItemTile*>()) {
        if (tile->id() <= 0) continue;
        ++items;
        const ItemCard before = gear->cardFor(tile->id()), after = inLanguage(before);
        for (const QString& t : {after.name, after.typeLine})
            if (english(t)) missing.insert("name: " + t);
        for (const auto& [section, heading] : after.headings)
            if (english(heading)) missing.insert("heading: " + heading);
        for (std::size_t i = 0; i < after.rows.size(); ++i)
            for (const QString& t : {after.rows[i].text, after.rows[i].detailText}) {
                if (t.isEmpty()) continue;
                ++rows;
                if (english(t)) missing.insert(t);
                else ++found;
            }
    }
    checkPage(*gear, "the Gear tab", check);
    for (const QString& m : missing) lines << "     in English: " + m;
    check(items > 0 && found * 100 >= rows * 95, QString("item cards: %1 of %2 rows of %3 items are translated").arg(found).arg(rows).arg(items));

    // Shown in the language, kept in English.
    const auto* undo = w.findChild<QAction*>("undo");
    check(undo && !undo->isEnabled() && !w.windowTitle().contains('*'), "showing it changes nothing in the build");
    QStringList labels = gear->inventoryLabels();
    check(!labels.isEmpty() && !labels.join(' ').contains(QRegularExpression("[\\p{Han}\\p{Cyrillic}]")), "the build's items keep their English names");
    // The search box finds an item by either language's words.
    if (const auto tiles = gear->findChildren<ItemTile*>(); !tiles.isEmpty()) {
        const int all = gear->inventoryShown();
        gear->searchInventory("+");
        const int both = gear->inventoryShown();
        gear->searchInventory(QString::fromUtf8(lang::running() == "ru" ? "урон" : "伤害"));
        const int other = gear->inventoryShown();
        gear->searchInventory("Damage");
        const int en = gear->inventoryShown();
        gear->searchInventory({});
        lines << QString("     inventory: %1 items, %2 with a +, %3 by the translated word, %4 by the English one").arg(all).arg(both).arg(other).arg(en);
        check(all == 0 || (other > 0 && en > 0), "the inventory search takes both languages");
    }

    // Dev: TOB_LANGUAGE_SHOT=<folder> saves the Settings panes, the Gear tab and its cards.
    const QString dir = qEnvironmentVariable("TOB_LANGUAGE_SHOT");
    const nlohmann::json build = openedBuild();
    if (dir.isEmpty()) {
        checkCrafting(*gear, build, check, {});
        checkSkills(w, check, lines, {});
        checkMain(w, check, {});
        return;
    }
    useRealFonts(w);
    w.grab().save(QDir(dir).filePath("gear.png"));
    if (auto* popup = gear->findChild<ItemCardPopup*>()) {
        int shot = 0;
        for (ItemTile* tile : gear->findChildren<ItemTile*>()) {
            if (tile->id() <= 0) continue;
            popup->setDetails(++shot % 2 == 0);
            emit tile->hovered();
            QApplication::processEvents();
            popup->grab().save(QDir(dir).filePath(QString("card_%1.png").arg(shot)));
        }
        popup->hide();
    }
    auto* panes = dialog->findChild<QListWidget*>("settingsPanes");
    dialog->show();
    for (int i = 0; i < panes->count(); ++i) {
        panes->setCurrentRow(i);
        QApplication::processEvents();
        dialog->grab().save(QDir(dir).filePath(QString("settings_%1.png").arg(i + 1)));
    }
    if (auto* report = dialog->findChild<QDialog*>("translationShot")) {
        report->grab().save(QDir(dir).filePath("suggest.png"));
        report->close();
    }
    dialog->close();
    checkCrafting(*gear, build, check, dir);
    checkSkills(w, check, lines, dir);
    checkMain(w, check, dir);
}
