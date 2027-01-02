// The Crafter self-check, area "skills" (craft_selftest.h).
// Skills: slots, supports and their ranking, gem levels, skill cards, Scent Bottles, Module affixes.
#include "craft_selftest.h"

#include "Effects.h"
#include "GameLog.h"
#include "HeroEditor.h"
#include "PriceCheck.h"
#include "SkillBoard.h"
#include "SkillCard.h"
#include "SkillPicker.h"
#include "Theme.h"

#include "tob/Build.h"
#include "tob/SkillDps.h"
#include "tob/Upgrades.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QGroupBox>
#include <QHelpEvent>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QSpinBox>
#include <QTimer>

#include <cmath>
#include <cstdio>
#include <iostream>

namespace {

// Full DPS: the main skill's box is ticked and locked; ticking Biting Cold's adds its DPS, unticking takes it out. The
// rotation boxes show only on Full DPS skills cast by hand, and only when there are two (owner, 2026-12-04).
void checkSkillsTabFullDps(const tob::GameData& game, SkillsEditor& skillTab, nlohmann::json& skillBuild) {
    auto* mainFull = skillTab.findChild<QCheckBox*>("fullDps_0");
    auto* curseFull = skillTab.findChild<QCheckBox*>("fullDps_4");
    const double alone = tob::buildDps(game, skillBuild);
    const bool mainLocked = mainFull && mainFull->isChecked() && !mainFull->isEnabled();
    if (curseFull) curseFull->setChecked(true);
    const bool flagged = skillBuild["skills"]["active"][4].value("full_dps", false);
    const tob::FullDpsResult fullDps = tob::calculateFullDps(game, skillBuild);
    if (curseFull) curseFull->setChecked(false);
    std::printf("    full DPS: %.4g alone, %.4g with Biting Cold (%zu parts)\n", alone, fullDps.dps, fullDps.parts.size());
    check(mainLocked && flagged && fullDps.parts.size() == 2 && fullDps.parts[1].skill == "Biting Cold" &&
              std::abs(fullDps.dps - (alone + fullDps.parts[1].dps)) <= fullDps.dps * 1e-9 &&
              !skillBuild["skills"]["active"][4].contains("full_dps") &&
              std::abs(tob::buildDps(game, skillBuild) - alone) <= alone * 1e-9,
          "Skills tab: Full DPS ticks add a skill's DPS, the main skill always counted");
    QSpinBox* rotation[5] = {};
    for (int i = 0; i < 5; ++i) rotation[i] = skillTab.findChild<QSpinBox*>(QString("rotationCasts_%1").arg(i));
    auto* curseHand = skillTab.findChild<QCheckBox*>("handCast_4");
    if (!rotation[0] || !rotation[1] || !rotation[4] || !curseFull || !curseHand) {
        check(false, "Skills tab: the rotation boxes are there");
        return;
    }
    const bool aloneHidden = rotation[0]->isHidden() && rotation[4]->isHidden();
    curseFull->setChecked(true);
    const bool pairShown = !rotation[0]->isHidden() && !rotation[4]->isHidden() && rotation[1]->isHidden();
    curseHand->setChecked(false);
    const bool notByHand = rotation[0]->isHidden() && rotation[4]->isHidden();
    curseHand->setChecked(true);
    curseFull->setChecked(false);
    std::printf("    rotation boxes: alone hidden %d, pair shown %d, not by hand hidden %d\n", aloneHidden, pairShown, notByHand);
    check(aloneHidden && pairShown && notByHand && rotation[0]->isHidden(),
          "Skills tab: the rotation boxes show only with two Full DPS skills cast by hand");
}

// The skill pickers' numbers (2026-12-10): the main skill's slot shows the DPS each skill gives there, another slot the
// change; each the DPS of the build once the skill is picked at that level, best first.
void checkSkillRanks(const tob::GameData& game, SkillsEditor& cards, const nlohmann::json& build) {
    const auto dpsOf = [&](const nlohmann::json& b) { return mainSkillDps(game, b); };
    for (const auto& [kind, index] : {std::pair<std::string, int>{"active", 0}, {"active", 2}, {"passive", 0}}) {
        std::unique_ptr<SkillPicker> picker = cards.skillPicker(kind, index);
        picker->offerLevel(20);
        picker->waitRanksForTest();
        const QStringList names = picker->shownForTest();
        bool sorted = !names.isEmpty();
        for (qsizetype i = 1; i < names.size(); ++i)
            sorted = sorted && !(picker->changeForTest(names[i]) > picker->changeForTest(names[i - 1]));
        check(sorted, "the skill picker (" + kind + " " + std::to_string(index + 1) + ") lists the best DPS first");
        const QString best = names.value(0);
        const nlohmann::json list = build["skills"][kind];
        const std::string held = list[index].is_object() ? list[index].value("name", "") : "";
        for (const int level : {20, 1}) {
            picker->offerLevel(level);
            picker->waitRanksForTest();
            nlohmann::json after = build;
            SkillsEditor editor(game.skills, game.traits);
            editor.setBuild(&after);
            editor.setSkillAt(kind, index, best, level);
            const double dps = dpsOf(after), shown = picker->changeForTest(best);
            const double want = kind == "active" && index == 0 ? dps : dps / dpsOf(build) - 1.0;
            std::cout << "    " << kind << " " << index + 1 << " (" << held << "): " << best.toStdString() << " Lv " << level << " -> "
                      << shown << "\n";
            check(std::abs(shown - want) <= 1e-9 * std::max(1.0, std::abs(want)),
                  "its number is the DPS picking the skill gives (level " + std::to_string(level) + ")");
        }
    }
}

// The same active skill in two slots (owner, 2026-12-22, issue 26): the picker offers one another slot has, not an aura or
// its Precise version; the copies keep their slots, supports and levels, and a game import keeps each one's own rolls.
void checkSameSkillTwice(const tob::GameData& game) {
    nlohmann::json build = {{"skills", {{"main", "Thunder Spike"},
                                        {"active", {{{"name", "Thunder Spike"}, {"level", 20}}, nullptr, {{"name", "Aim"}}}},
                                        {"passive", {{{"name", "Precise: Cruelty"}}}}}}};
    SkillsEditor editor(game.skills, game.traits);
    editor.setBuild(&build);
    const QStringList actives = editor.skillPicker("active", 1)->shownForTest();
    const QStringList passives = editor.skillPicker("passive", 1)->shownForTest();
    check(actives.contains("Thunder Spike") && actives.contains("Aim"), "the active picker offers a skill another active slot has");
    check(!passives.contains("Cruelty") && !passives.contains("Precise: Cruelty") && passives.contains("Precise: Fearless"),
          "the passive picker leaves out an aura another slot has, and its other version");
    editor.setSkillAt("active", 1, "Thunder Spike", 10);
    nlohmann::json& active = build["skills"]["active"];
    active[1]["supports"][1] = {{"name", "Multistrike"}, {"level", 3}};
    check(active[0].value("name", "") == "Thunder Spike" && active[1].value("name", "") == "Thunder Spike" && active[1].value("level", 0) == 10,
          "a second copy goes in its slot at its own level");
    nlohmann::json again = build;
    SkillsEditor::normalize(again, game.skills);
    check(again["skills"] == build["skills"], "opening a build leaves the main skill's second copy in its slot");
    editor.setSkillLevels({{"Thunder Spike", 25}, {"Thunder Spike (2)", 15}});
    check(editor.cardForTest("active:0").second == 25 && editor.cardForTest("active:1").second == 15, "each copy shows its own level");
    // The calculation may give the plain name to the second copy (a buff whose second copy is the stronger one).
    editor.setSkillLevels({{"Thunder Spike", 25}, {"Thunder Spike (2)", 15}}, {"Thunder Spike (2)", "Thunder Spike", "Aim"});
    check(editor.cardForTest("active:0").second == 15 && editor.cardForTest("active:1").second == 25, "a copy's level goes by the name it was read under");
    editor.moveSkill("active", 1, 0);
    check(active[0].value("level", 20) == 10 && active[0]["supports"][1].is_object() && active[1].value("level", 20) == 20 &&
              build["skills"].value("main", "") == "Thunder Spike",
          "swapping two copies swaps their levels and supports");
    gamelog::Character log;
    log.skills = build["skills"];
    log.skills["active"][0]["supports"][1] = {{"name", "Multistrike"}, {"_keep", true}};
    log.skills["active"][1]["supports"][1] = {{"name", "Multistrike"}, {"_keep", true}};
    active[1]["supports"][1] = {{"name", "Multistrike"}, {"level", 7}};
    gamelog::applyCharacter(build, log);   // writes the skills anew
    const nlohmann::json& imported = build["skills"]["active"];
    check(imported[0]["supports"][1].value("level", 0) == 3 && imported[1]["supports"][1].value("level", 0) == 7,
          "a game import keeps each copy's own support rolls");
}

// An active slot's picker (`all`: what it lists) lists actives only. The base gem level (2026-12-08): it offers slot 1's, 1 to 21; picking the same skill at another level
// changes only "level", in one change (one Undo step), and 20 leaves it unwritten.
void checkPickerLevel(SkillsEditor& cards, nlohmann::json& build, const SkillPicker& picker, const QStringList& all,
                             const tob::GameData& game) {
    checkSameSkillTwice(game);
    check(all.contains("Chromatic Shot") && !all.contains("Precise: Frigid Domain") && !all.contains("Spell Tangle"),
          "an active slot's picker lists active skills only");
    nlohmann::json& slot0 = build["skills"]["active"][0];
    const int was = slot0.value("level", 20);
    check(picker.level() == std::clamp(was, 1, 21), "the skill picker offers the slot's base gem level");
    const QString name = QString::fromStdString(slot0.value("name", ""));
    int changes = 0;
    auto counter = QObject::connect(&cards, &SkillsEditor::changed, [&changes] { ++changes; });
    cards.setSkillAt("active", 0, name, 21);
    const bool at21 = slot0.value("level", 0) == 21 && !slot0.contains("level_guessed") && changes == 1;
    cards.setSkillAt("active", 0, name, 20);
    const bool at20 = !slot0.contains("level") && changes == 2;
    cards.setSkillAt("active", 0, name, was);
    QObject::disconnect(counter);
    check(at21 && at20 && slot0.value("level", 20) == was, "a picked base gem level is written in one change; 20 is left unwritten");
    const nlohmann::json& skills = game.skills;
    checkSkillRanks(game, cards, build);
    // The main skill's support picker works its DPS changes out at the gem level picked: a listed support with a level
    // table (the best-ranked) adds less at level 1.
    cards.selectSkillForTest("active", 0);
    int open = 0;   // the last slot with a plain support (or none): the picks go there
    for (int k = 0; k < 5; ++k)
        if (k >= static_cast<int>(slot0["supports"].size()) || !slot0["supports"][k].is_object() ||
            slot0["supports"][k].value("name", "").find('(') == std::string::npos)
            open = k;
    std::unique_ptr<SkillPicker> supports = cards.supportPicker(open);
    if (supports) {   // it opens before their DPS is known, by name, and then ranks them (2026-12-23)
        const QStringList first = supports->shownForTest();
        const bool unranked = std::all_of(first.begin(), first.end(), [&](const QString& n) { return std::isnan(supports->changeForTest(n)); });
        supports->waitRanksForTest();
        const QStringList ranked = supports->shownForTest();
        bool best = true;
        for (qsizetype i = 1; i < ranked.size(); ++i) {
            const double a = supports->changeForTest(ranked[i - 1]), b = supports->changeForTest(ranked[i]);
            best = best && (std::isnan(b) || (!std::isnan(a) && a >= b));
        }
        check(first.size() > 10 && unranked && best && !std::isnan(supports->changeForTest(ranked.front())) &&
                  QSet<QString>(first.begin(), first.end()) == QSet<QString>(ranked.begin(), ranked.end()),
              "the support picker opens before the DPS changes are worked out, then sorts them best first");
        // The same figures as the slot's ranked list, which is worked out before it returns.
        const QComboBox* list = cards.rankSupportsForTest(open);
        int same = 0, other = 0;
        for (int i = 0; i < list->count(); ++i)
            if (const double c = supports->changeForTest(list->itemText(i)); !std::isnan(c) && list->itemData(i, Qt::UserRole + 7).isValid())
                (std::abs(c - list->itemData(i, Qt::UserRole + 7).toDouble()) < 1e-9 ? same : other)++;
        check(same > 10 && other == 0, "the picker's figures are the ranked list's");
    }
    QString support;
    double before = 0.0, at1 = std::numeric_limits<double>::quiet_NaN();
    if (supports) {
        supports->waitRanksForTest();
        for (const QString& n : supports->shownForTest()) {
            const auto card = skills.find(n.toStdString());
            if (support.isEmpty() && card != skills.end() && !card->value("levels", nlohmann::json::array()).empty() &&
                !std::isnan(supports->changeForTest(n))) {   // the best-ranked one
                support = n;
                before = supports->changeForTest(n);
            }
        }
        supports->offerLevel(1);
        supports->waitRanksForTest();
        at1 = supports->changeForTest(support);
    }
    std::cout << "    " << support.toStdString() << " at gem level 1: " << at1 << ", at 20: " << before << "\n";
    check(!support.isEmpty() && !std::isnan(at1) && at1 < before, "the support picker's DPS changes follow its gem level");
}

// Support tooltips on Homing Frost Bolt (slot 4 holds Ailment Termination): a support its card rules out is
// refused without a number, another one shows the change against what it replaces.
void checkSupportTooltips(const Selftest& self) {
    const tob::GameData& game = self.game;
    const nlohmann::json myth = readJson(self.dataDir / "builds" / "youga_myth_test.json");
    nlohmann::json skillBuild = myth;
    SkillsEditor skillTab(game.skills, game.traits);
    skillTab.setDpsFunction([&game](const nlohmann::json& b) { return tob::buildDps(game, b); });
    skillTab.setBuild(&skillBuild);
    skillTab.selectSkillForTest("active", 0);
    const QString now = skillTab.supportTooltip(3, "Ailment Termination"), mass = skillTab.supportTooltip(3, "Mass Effect"),
                  control = skillTab.supportTooltip(3, "Control Spell");
    std::printf("    support now: %s\n    Mass Effect: %s\n    Control Spell: %s\n", qPrintable(now), qPrintable(mass),
                qPrintable(control));
    checkSkillsTabFullDps(game, skillTab, skillBuild);
    check(now.startsWith("In this slot now") && mass.contains("cannot support Homing Frost Bolt") && !mass.contains("%") &&
              control.contains("(replacing Ailment Termination)") && control.contains(" DPS (<span"),
          "support tooltips show the DPS change, or that the card rules the skill out");
    QComboBox* slot4 = nullptr;
    for (QComboBox* c : skillTab.findChildren<QComboBox*>())
        if (c->view()->viewport()->property("tobSupportSlot").toInt() == 3 && c->view()->viewport()->property("tobSupportSlot").isValid())
            slot4 = c;
    skillTab.rankSupportsForTest(3);   // a dropdown is filled as it opens
    check(slot4 && slot4->findText("Mass Effect") < 0 && slot4->findText("Control Spell") >= 0 &&
              slot4->findText("Ailment Termination") >= 0,
          "support dropdowns leave out supports that cannot support the skill");
    check(slot4 && slot4->findText("Multiple Projectiles") < 0 && skillTab.removeSupport(0) &&
              skillTab.rankSupportsForTest(3)->findText("Multiple Projectiles") >= 0,
          "a support the skill has in another slot is not offered again until that slot is emptied");
}

// Active slots list active skills only, passive slots passive skills only (alpha bug: auras in active slots).
void checkSlotLists(const Selftest& self) {
    const tob::GameData& game = self.game;
    SkillsEditor slotsEditor(game.skills, game.traits);
    auto combos = slotsEditor.findChildren<QComboBox*>();
    // Vigilant's "Merged with" and a Module's variant
    combos.removeIf([](const QComboBox* c) { return c->objectName() == "mergedMagus" || c->objectName() == "moduleVariant"; });
    check(combos.size() >= 9 && combos[0]->findText("Precise: Frigid Domain") < 0 && combos[0]->findText("Homing Frost Bolt") > 0 &&
              combos[5]->findText("Homing Frost Bolt") < 0 && combos[5]->findText("Precise: Frigid Domain") > 0,
          "active and passive slots list their own skills");
}

// The support dropdowns rank their options by DPS, best first, each with its change (the current one ±0%).
void checkSupportRanking(const Selftest& self) {
    const tob::GameData& game = self.game;
    const std::filesystem::path& dataDir = self.dataDir;
    nlohmann::json ranked = readJson(dataDir / "builds" / "youga_ultimate_one.json");
    SkillsEditor rankTab(game.skills, game.traits);
    rankTab.setDpsFunction([&](const nlohmann::json& b) { return tob::buildDps(game, b); });
    rankTab.setBuild(&ranked);
    QElapsedTimer timer;
    timer.start();
    QComboBox* slot2 = nullptr;
    int rankedSlot = 0;
    for (int k = 1; k < 5 && !slot2; ++k)   // a slot a hero trait does not lock
        if (QComboBox* c = rankTab.rankSupportsForTest(k); c->count() > 0 && c->itemData(0, Qt::UserRole + 7).isValid()) {
            slot2 = c;
            rankedSlot = k;
        }
    const qint64 ms = timer.elapsed();
    if (!slot2) slot2 = rankTab.rankSupportsForTest(1);
    bool sorted = slot2->count() > 10, currentZero = false;
    const int first = slot2->itemText(0) == "(Empty)" ? 1 : 0;   // "(Empty)" stays pinned at the top
    for (int i = 0; i < slot2->count(); ++i) {
        const QVariant v = slot2->itemData(i, Qt::UserRole + 7);
        if (i < first) continue;
        sorted = sorted && v.isValid() && (i == first || v.toDouble() <= slot2->itemData(i - 1, Qt::UserRole + 7).toDouble());
        if (i == slot2->currentIndex()) currentZero = std::abs(v.toDouble()) < 1e-12;
    }
    std::printf("    ranked %d supports in %lld ms\n", slot2->count(), static_cast<long long>(ms));
    check(sorted && currentZero, "a support dropdown lists its options by DPS, best first, the current one at 0%");
    if (const char* shot = env("TOB_RANK_SHOT")) {   // optional picture of the open list, for a visual check
        rankTab.resize(1200, 800);
        rankTab.show();
        slot2->showPopup();
        QApplication::processEvents();
        slot2->view()->window()->grab().save(shot);
        slot2->hidePopup();
    }
    // Dev: TOB_RANK_BUILD=<build.json> times the ranking of each support slot of that build's first skill.
    if (const char* path = env("TOB_RANK_BUILD")) {
        nlohmann::json timed = readJson(path);
        SkillsEditor timedTab(game.skills, game.traits);
        timedTab.setModuleAffixes(game.moduleAffixes);
        timedTab.setDpsFunction([&](const nlohmann::json& b) { return tob::buildDps(game, b); });
        timedTab.setBuild(&timed);
        for (int k = 0; k < 5; ++k) {
            QElapsedTimer t;
            t.start();
            const QComboBox* c = timedTab.rankSupportsForTest(k);
            std::printf("    %s slot %d: %d options in %lld ms\n", path, k + 1, c->count(), static_cast<long long>(t.elapsed()));
        }
    }
    const qint64 again = [&] { QElapsedTimer t; t.start(); rankTab.rankSupportsForTest(rankedSlot); return t.elapsed(); }();
    check(again < 200, "opening it again on the same build reuses the ranking");
    // A support whose build cannot be worked out (the DPS function throws on a worker) goes last, unlabelled.
    nlohmann::json failing = ranked;
    SkillsEditor failTab(game.skills, game.traits);
    QString bad;   // a support the build does not use anywhere yet
    for (int i = 0; i < slot2->count() && bad.isEmpty(); ++i)
        if (slot2->itemText(i) != "(Empty)" &&
            failing.dump().find("\"" + slot2->itemText(i).toStdString() + "\"") == std::string::npos)
            bad = slot2->itemText(i);
    failTab.setDpsFunction([&](const nlohmann::json& b) {
        if (b.dump().find("\"" + bad.toStdString() + "\"") != std::string::npos) throw std::runtime_error("test");
        return tob::buildDps(game, b);
    });
    failTab.setBuild(&failing);
    QComboBox* failed = failTab.rankSupportsForTest(rankedSlot);
    const int last = failed->count() - 1;
    check(!bad.isEmpty() && last > 0 && failed->itemText(last) == bad && !failed->itemData(last, Qt::UserRole + 7).isValid(),
          "a support whose DPS cannot be worked out is listed last, with no change shown");
}

// Gem levels: below 20 is saved and lowers DPS; back at 20 the key goes and DPS returns.
void checkGemLevels(const Selftest& self) {
    const CraftData& data = self.data;
    const tob::GameData& game = self.game;
    const std::filesystem::path& dataDir = self.dataDir;
    const QString& iconDir = self.iconDir;
    nlohmann::json leveled = readJson(dataDir / "builds" / "youga_ultimate_one.json");
    SkillsEditor levels(game.skills, game.traits);
    levels.setBuild(&leveled);
    const double at20 = mainSkillDps(game, leveled);
    QSpinBox* mainLevel = nullptr;
    int levelBoxes = 0;
    for (QSpinBox* box : levels.findChildren<QSpinBox*>())
        if (box->prefix() == "Lv ") {
            if (!mainLevel) mainLevel = box;
            ++levelBoxes;
        }
    // 5 active + 4 passive + 5 support slots, and the 3 Special Ammo slots (hidden without Ranger of Glory).
    check(mainLevel && levelBoxes == 17 && mainLevel->isEnabled() && mainLevel->value() == 20,
          "every skill and support slot has a gem level box");
    if (const char* shot = env("TOB_SKILLS_SHOT")) {   // optional screenshot for a visual check
        setSkillIconDir(iconDir);
        levels.setBuild(&leveled);
        levels.setEnergy(188, 175);
        levels.resize(1300, 720);
        levels.show();
        QApplication::processEvents();
        levels.grab().save(shot);
    }
    if (mainLevel) {
        mainLevel->setValue(15);
        const double at15 = mainSkillDps(game, leveled);
        check(leveled["skills"]["active"][0].value("level", 0) == 15 && at15 < at20, "a level-15 main skill deals less");
        mainLevel->setValue(20);
        check(!leveled["skills"]["active"][0].contains("level") &&
                  std::abs(mainSkillDps(game, leveled) - at20) <= at20 * 1e-9,
              "back at level 20 the build is unchanged");
    }
    // Item Energy: saved on the inventory item, mirrored to worn gear, and counted by the engine.
    GearEditor gearEnergy(data);
    gearEnergy.setBuild(&leveled);
    auto* slider = gearEnergy.findChild<QWidget*>("gearEnergy");
    auto* energy = slider ? slider->findChild<QSpinBox*>() : nullptr;
    const double energyBefore = tob::loadBuild(game, leveled).config.var("energy").value_or(-1);
    const auto& first = leveled["inventory"][0];
    bool worn = false;
    for (const auto& [slot, id] : leveled["equipped"].items()) worn = worn || id == first["id"];
    if (energy) energy->setValue(40);
    const double energyAfter = tob::loadBuild(game, leveled).config.var("energy").value_or(-1);
    check(energy && (energy->maximum() == 61 || energy->maximum() == 122) &&
              leveled["inventory"][0].value("energy", 0) == 40 && energyAfter - energyBefore == (worn ? 40 : 0),
          "item Energy is saved and counted when worn");
}

// Hover cards (owner, 2026-11-02): hovering a skill or support, on a hexagon or in a dropdown, shows its card with a
// Tags section of coloured bubbles, at the level the DPS uses. TOB_SKILLCARD_SHOT=<png> saves examples.
void checkSkillHoverCards(const Selftest& self) {
    const tob::GameData& game = self.game;
    const std::filesystem::path& dataDir = self.dataDir;
    const QString& iconDir = self.iconDir;
    nlohmann::json gemma = readJson(dataDir / "builds" / "Min_Maxed_Gemma2_Chromeshot.json");
    SkillsEditor::normalize(gemma, game.skills);
    setSkillIconDir(iconDir);
    SkillsEditor cards(game.skills, game.traits);
    cards.setBuild(&gemma);
    cards.setSkillLevels(tob::loadBuild(game, gemma).skillLevels);
    cards.setDpsFunction([&](const nlohmann::json& b) { return mainSkillDps(game, b); });
    cards.selectSkillForTest("active", 0);
    cards.resize(1300, 760);
    cards.show();
    QApplication::processEvents();
    const auto [mainName, mainLevel] = cards.cardForTest("active:0");
    check(mainName == "Chromatic Shot" && mainLevel == 33, "the main skill's card shows it at its DPS level (33)");
    const auto [supName, supLevel] = cards.cardForTest("support:0");
    check(supName == "Spell Tangle" && supLevel == 28, "a support's card shows it at its level on this skill (28)");
    check(cards.cardForTest("active:7").first.isEmpty(), "an empty slot has no card");
    // A real hover: the tooltip event on the centre hexagon brings the card up; leaving hides it.
    HexButton* centre = nullptr;
    for (HexButton* hex : cards.findChildren<HexButton*>())
        if (hex->property("tobCard").toString() == "centre") centre = hex;
    bool shown = false;
    if (centre) {
        QHelpEvent hover(QEvent::ToolTip, QPoint(10, 10), centre->mapToGlobal(QPoint(10, 10)));
        QApplication::sendEvent(centre, &hover);
        QApplication::processEvents();
        shown = SkillCard::instance()->isVisible();
    }
    check(shown, "hovering the selected skill's hexagon shows its card");
    const QStringList chromatic = SkillCard::linesAt(game.skills["Chromatic Shot"], 33);
    check(!chromatic.isEmpty() && chromatic.join(" ").contains("Projectile"), "the card's lines come from its level table");
    check(tagColor("Fire") != tagColor("Cold") && tagColor("Some New Tag") == tagColor("Some New Tag"),
          "tags have their own colours, a new tag a steady one");
    const char* shot = env("TOB_SKILLCARD_SHOT");
    const QString base = shot ? QString(shot).chopped(4) : QString();
    // The tab with the card where the hover puts it, for the centre skill and a support hexagon.
    auto hoverShot = [&](const QString& where, const QString& file) {
        for (HexButton* hex : cards.findChildren<HexButton*>())
            if (hex->property("tobCard").toString() == where) {
                QHelpEvent hover(QEvent::ToolTip, QPoint(10, 10), hex->mapToGlobal(QPoint(10, 10)));
                QApplication::sendEvent(hex, &hover);
                QApplication::processEvents();
                QPixmap tab = cards.grab();
                QPainter paint(&tab);
                paint.drawPixmap(SkillCard::instance()->pos() - cards.mapToGlobal(QPoint(0, 0)), SkillCard::instance()->grab());
                paint.end();
                tab.save(base + "_" + file + ".png");
                SkillCard::instance()->grab().save(base + "_" + file + "_card.png");
            }
    };
    if (shot && shown) {
        SkillCard::instance()->grab().save(base + "_main.png");
        hoverShot("centre", "hover_centre");
        hoverShot("support:0", "hover_support");
        hoverShot("passive:3", "hover_passive");
    }
    // Each kind once: an Aura (passive), a canvas support, a support slot with its DPS note, a Module.
    const std::vector<std::tuple<QString, int, QString, QString>> examples = {
        {"Precise: Frigid Domain", 20, QString(), "aura"},
        {"Chromatic Shot: Condensed Cold (Noble)", 27, QString(), "noble"},
        {"Multiple Projectiles", 24, cards.supportTooltip(3, "Multiple Projectiles"), "support"},
        {"Module: Dwarven Automaton", 20, QString(), "module"},
        {"Arcane Circle", 20, QString(), "empower"}};
    for (const auto& [name, level, note, file] : examples) {
        SkillCard::showFor(&game.skills[name.toStdString()], name, level, note, QRect(100, 100, 40, 40));
        QApplication::processEvents();
        check(SkillCard::instance()->isVisible(), (name + "'s card shows").toStdString());
        if (shot) SkillCard::instance()->grab().save(base + "_" + file + ".png");
    }
    // The sizes the Area tab reads lie among a card's stats; only the game's own are shown.
    for (const QString name : {"Thunder Slash", "Moon Strike", "Leap Attack", "Flame Jet"}) {
        SkillCard::showFor(&game.skills[name.toStdString()], name, 20, QString(), QRect(100, 100, 40, 40));
        QApplication::processEvents();
        const auto* weapons = SkillCard::instance()->findChild<QLabel*>("skillCardWeapons");
        const std::string takes = game.skills[name.toStdString()].value("restriction", "");
        check((weapons ? weapons->text().toStdString() : std::string()) == takes, (name + "'s card names the weapons it takes, if it is limited to any").toStdString());
        QString stats;
        for (const QLabel* l : SkillCard::instance()->findChildren<QLabel*>())
            if (l->text().contains("Main Stat: ")) stats = l->text();
        check(!stats.isEmpty() && !stats.contains("Radius") && !stats.contains("Fan Angle") && !stats.contains("Width") && !stats.contains("Widens"),
              (name + "'s card shows the game's stats, not the Area tab's sizes").toStdString());
        if (shot) SkillCard::instance()->grab().save(base + "_sizes_" + QString(name).remove(' ') + ".png");
    }
    // Noble and Magnificent supports show their stars and rolled lines with the roll's tier; Activation Mediums
    // each rolled line with its own tier (as the gear section's boxes).
    const SkillCard::Roll noble = cards.supportRollForTest(4);
    check(noble.stars == 5 && noble.starBonus == 20.0 && noble.rolled.size() == 1 && noble.rolled[0].second == 0 &&
              noble.rolled[0].first.contains("+30% additional Hit Damage") && !noble.fixed.join(" ").contains("+20%"),
          "a 5-star T0 Noble support's card: 5 stars (+20%), its +30% roll at T0, the star line not repeated");
    const SkillCard::Roll magnificent = cards.supportRollForTest(2);
    check(magnificent.stars == 5 && !magnificent.rolled.empty() && magnificent.rolled[0].second == 0,
          "a Magnificent support's card shows its stars and T0 roll");
    if (shot) {
        hoverShot("support:4", "hover_noble");
        hoverShot("support:2", "hover_magnificent");
    }
    cards.selectSkillForTest("active", 1);   // Ice Bond: Activation Medium: Elite at T2 and T1
    QApplication::processEvents();
    const SkillCard::Roll medium = cards.supportRollForTest(0);
    check(medium.stars == 0 && medium.rolled.size() == 2 && medium.rolled[0].second == 2 && medium.rolled[1].second == 1 &&
              medium.rolled[0].first.contains("10"),
          "an Activation Medium's card shows each rolled line with its tier (T2 10%, T1)");
    if (shot) hoverShot("support:0", "hover_medium");
    check(cards.supportRollForTest(1).rolled.empty(), "a levelled support has no roll");
    // Near the screen's right edge the card opens to the left, and always stays wholly on the screen.
    if (const QScreen* screen = QGuiApplication::primaryScreen()) {
        const QRect area = screen->availableGeometry();
        bool inside = true;
        for (const QRect& anchor : {QRect(area.right() - 60, 80, 50, 50), QRect(area.right() - 300, area.bottom() - 20, 50, 50),
                                    QRect(area.left() + 5, area.top(), 50, 50)}) {
            SkillCard::showFor(&game.skills["Spell Tangle"], "Spell Tangle", 28, cards.supportTooltip(0, "Spell Tangle"), anchor);
            QApplication::processEvents();
            inside = inside && area.contains(SkillCard::instance()->frameGeometry());
        }
        check(inside, "the card stays on the screen beside hexagons at its edges");
    }
    // The pickers that replace the dropdowns (owner, 2026-11-02): a skill slot lists its kind's skills with a search
    // and a tag filter ("All" at the start, picked tags narrow the list); a support picker lists the supports that
    // fit the skill and are not on it, shows the skill's five slots, fills the free ones in order or changes the one
    // clicked, with each change's Energy.
    {
        std::unique_ptr<SkillPicker> skills = cards.skillPicker("active", 0);
        const QStringList all = skills->shownForTest();
        skills->searchForTest("chromatic");
        const QStringList found = skills->shownForTest();
        skills->searchForTest("");
        check(found.contains("Chromatic Shot") && found.size() < all.size(), "the skill picker's search narrows the list");
        skills->setTagPickedForTest("Spell", true);
        const QStringList spells = skills->shownForTest();
        skills->setTagPickedForTest("Area", true);
        const QStringList spellArea = skills->shownForTest();
        skills->allTagsForTest();
        check(spells.contains("Chromatic Shot") && !spells.isEmpty() && spells.size() < all.size() &&
                  spellArea.size() <= spells.size() && spellArea.size() < all.size() && skills->shownForTest() == all,
              "a picked tag shows only its skills, a second narrows them, All shows every skill");
        if (shot) {
            skills->setTagPickedForTest("Spell", true);
            skills->resize(1200, 780);
            skills->show();
            QApplication::processEvents();
            skills->grab().save(base + "_picker_skill.png");
            skills->hide();
        }

        checkPickerLevel(cards, gemma, *skills, all, game);
        // Myth, 2026-11-03: a skill's name on the left only selects its slot; the board's skill hexagon opens the
        // picker for it.
        {
            QString opened;
            auto watchModal = [&opened] {
                QTimer::singleShot(0, [&opened] {
                    if (QWidget* modal = QApplication::activeModalWidget()) {
                        opened = modal->metaObject()->className();
                        static_cast<QDialog*>(modal)->reject();
                    }
                });
            };
            auto* name = cards.findChild<QPushButton*>("pickActive_2");
            auto* skillHex = cards.findChild<HexButton*>("skillCentre");
            watchModal();
            if (name) name->click();
            QApplication::processEvents();
            const bool selectOnly = name && opened.isEmpty() && cards.selectedSkillForTest() == std::make_pair(std::string("active"), 2);
            watchModal();
            if (skillHex) skillHex->click();
            QApplication::processEvents();
            check(selectOnly && opened == "SkillPicker" && cards.selectedSkillForTest().second == 2,
                  "a skill name on the left selects its slot; the board's skill hexagon opens the skill picker");
        }
        cards.selectSkillForTest("active", 1);   // Ice Bond: Medium, Mass Effect, Well-Fought Battle, 2 empty slots
        QApplication::processEvents();
        std::unique_ptr<SkillPicker> supports = cards.supportPicker(3);
        const QStringList offered = supports ? supports->shownForTest() : QStringList();
        std::string why;
        const bool spellTangleOut = tob::supportFits(game.skills, "Ice Bond", "Spell Tangle", &why) == tob::SupportFit::DoesNotFit;
        check(supports && !offered.isEmpty() && !offered.contains("Mass Effect") && !offered.contains("Well-Fought Battle") &&
                  (!spellTangleOut || !offered.contains("Spell Tangle")) &&
                  std::none_of(offered.begin(), offered.end(), [](const QString& n) { return n.contains("(Noble)") && !n.startsWith("Ice Bond:"); }),
              "the support picker leaves out supports on the skill and those that cannot support it");
        const QStringList strip = supports ? supports->stripForTest() : QStringList();
        check(strip.size() == 5 && strip[1] == "Mass Effect" && strip[2] == "Well-Fought Battle" && strip[3] == "-" && strip[4] == "-",
              "the support picker shows the skill's five slots with their supports");
        auto ownSlot = [](const QString& n) {
            return n.startsWith("Activation Medium") || n.contains("(Noble)") || n.contains("(Magnificent)");
        };
        check(std::none_of(offered.begin(), offered.end(), ownSlot),
              "with slot 4 next, no Activation Medium, Magnificent or Noble support is listed");
        QStringList three;
        for (const QString& n : offered)
            if (three.size() < 3 && !ownSlot(n)) three << n;
        if (supports) {
            supports->clickSlotForTest(0);   // slot 1 clicked: Activation Mediums show
            const QStringList atOne = supports->shownForTest();
            supports->clickSlotForTest(0);
            const QStringList afterOne = supports->shownForTest();
            check(std::any_of(atOne.begin(), atOne.end(), [](const QString& n) { return n.startsWith("Activation Medium"); }) &&
                      std::none_of(atOne.begin(), atOne.end(), [](const QString& n) { return n.contains("(Noble)") || n.contains("(Magnificent)"); }) &&
                      std::none_of(afterOne.begin(), afterOne.end(), ownSlot),
                  "Activation Mediums show only with slot 1 clicked");
            supports->clickSlotForTest(4);   // slot 5 clicked: Noble supports (when any fit) and no Mediums
            const QStringList atFive = supports->shownForTest();
            QString noble;
            for (const QString& n : atFive)
                if (noble.isEmpty() && n.contains("(Noble)")) noble = n;
            check(std::none_of(atFive.begin(), atFive.end(), [](const QString& n) { return n.startsWith("Activation Medium"); }),
                  "with slot 5 clicked, no Activation Medium is listed");
            if (!noble.isEmpty()) {   // any slot, with slot 4 empty (owner, 2027-01-01)
                supports->clickForTest(noble);
                check(supports->stripForTest()[4] == noble && supports->canEquipForTest(),
                      "a Noble support goes in slot 5 with slot 4 empty");
                supports->clickForTest(noble);
            }
            supports->clickSlotForTest(4);
        }
        if (supports && three.size() == 3) {
            supports->waitRanksForTest();
            const double openedChange = supports->changeForTest(three[2]);
            supports->clickForTest(three[0]);
            supports->waitRanksForTest();   // worked out again for slot 5, with the picked one in slot 4
            const double picked = supports->changeForTest(three[0]), next = supports->changeForTest(three[2]);
            std::cout << "    live picker changes: " << three[2].toStdString() << " " << openedChange << " -> " << next << ", "
                      << three[0].toStdString() << " adds " << picked << "\n";
            check(!std::isnan(picked) && !std::isnan(next) && !std::isnan(openedChange),
                  "the support picker's DPS changes are worked out again with a picked support in place");
            supports->clickForTest(three[1]);
            auto places = supports->placements();
            check(places.size() == 2 && places[0].slot == 3 && places[0].energy == 50.0 && places[1].slot == 4 &&
                      places[1].energy == 100.0 && supports->canEquipForTest(),
                  "two picked supports fill the free slots 4 and 5, +50 and +100 Energy");
            supports->clickSlotForTest(1);   // Mass Effect: change only that one
            supports->clickForTest(three[2]);
            places = supports->placements();
            check(supports->stripForTest()[1] == three[2] + "<-Mass Effect" && places.size() == 3 && places[0].slot == 1 &&
                      places[0].energy == 0.0,
                  "a clicked slot takes the next pick in place of its support, for no Energy");
            if (shot) {
                supports->resize(1200, 900);
                supports->show();
                QApplication::processEvents();
                supports->grab().save(base + "_picker_support.png");
                supports->hide();
            }
            supports->clickForTest(three[2]);   // a second click undoes it
            places = supports->placements();
            check(supports->stripForTest()[1] == "Mass Effect" && places.size() == 2, "clicking a picked support again undoes it");
            check(cards.applySupports(places) == 2 && gemma["skills"]["active"][1]["supports"][3].value("name", "") == three[0].toStdString() &&
                      gemma["skills"]["active"][1]["supports"][4].value("name", "") == three[1].toStdString(),
                  "Equip puts the picked supports on the skill");
        }
        if (shot) {   // the board at a large window: its slots keep their spacing
            cards.resize(1700, 1000);
            QApplication::processEvents();
            cards.grab().save(base + "_board_large.png");
            cards.resize(1300, 760);
        }
        cards.selectSkillForTest("active", 0);
    }
    // A support dropdown's DPS note: the same text from the ranked list's figures as from a new calculation.
    cards.selectSkillForTest("active", 0);
    const QString uncached = cards.supportTooltip(3, "Projectile Penetration");
    cards.rankSupportsForTest(3);
    check(!uncached.isEmpty() && cards.supportTooltip(3, "Projectile Penetration") == uncached,
          "a ranked dropdown's DPS note matches a new calculation's");
    // A card of its own: opening a picker above closes any card.
    SkillCard::showFor(&game.skills["Spell Tangle"], "Spell Tangle", 28, QString(), QRect(100, 100, 40, 40));
    QApplication::processEvents();
    SkillCard::hideCard();
    check(SkillCard::instance()->isVisible(), "leaving keeps the card a moment, for the next hover");
    {
        QElapsedTimer waited;
        waited.start();
        while (SkillCard::instance()->isVisible() && waited.elapsed() < 1000) QApplication::processEvents();
    }
    check(!SkillCard::instance()->isVisible(), "the card hides after that moment");
    SkillCard::hideNow();
}

// Drag and drop: slot rules for supports, trait slots fixed, skills swapping with the main slot.
void checkDragAndDrop(const Selftest& self) {
    const tob::GameData& game = self.game;
    const std::filesystem::path& dataDir = self.dataDir;
    nlohmann::json moved = readJson(dataDir / "builds" / "youga_ultimate_one.json");
    SkillsEditor drag(game.skills, game.traits);
    drag.setBuild(&moved);
    const double start = mainSkillDps(game, moved);
    // Main skill: Activation Medium in 1, Clockwork Core (trait) in 2, Magnificent in 3, Noble in 5.
    check(!drag.canMoveSupport(3, 1) && !drag.canMoveSupport(1, 3), "the trait's Clockwork Core slot is fixed");
    check(!drag.moveSupport(2, 0) && !drag.moveSupport(4, 0) && !drag.moveSupport(0, 2) && !drag.moveSupport(2, 3),
          "Mediums, Magnificent and Noble supports stay in their slots");
    const auto& active = moved["skills"]["active"];
    const std::string main = active[0].value("name", ""), second = active[1].value("name", "");
    check(drag.moveSkill("active", 0, 1) && moved["skills"]["main"] == second && active[1].value("name", "") == main &&
              !active[1]["supports"][1].is_object(),
          "a skill dragged out of slot 1 leaves the trait's support behind");
    check(drag.moveSkill("active", 1, 0) && moved["skills"]["main"] == main &&
              active[0]["supports"][1].value("name", "") == "Clockwork Core" &&
              std::abs(mainSkillDps(game, moved) - start) <= start * 1e-9,
          "dragged back, the trait places Clockwork Core again and DPS is unchanged");
    // Slot 4 holds Selves of All Realms, placed by Spacetime Overlord: a skill cannot be dragged there, so slot 5.
    moved["skills"]["active"][2]["supports"] = {{{"name", "Multiple Projectiles"}}, nullptr, nullptr, nullptr, nullptr};
    moved["skills"]["active"][2]["supports"][1] = {{"name", "Multistrike"}};
    check(drag.moveSkill("active", 2, 4) && drag.moveSupport(0, 1) &&
              moved["skills"]["active"][4]["supports"][1].value("name", "") == "Multiple Projectiles" && drag.moveSupport(0, 3) &&
              !moved["skills"]["active"][4]["supports"][0].is_object() &&
              moved["skills"]["active"][4]["supports"][3].value("name", "") == "Multistrike",
          "plain supports swap, and move to an empty slot past other empty ones");
    nlohmann::json& three = moved["skills"]["active"][4]["supports"];
    three = {{{"name", "Multiple Projectiles"}}, {{"name", "Multistrike"}}, {{"name", "Recuperation"}}, nullptr, nullptr};
    check(!drag.canRemoveSupport(3) && drag.removeSupport(0) && !three[0].is_object() &&
              three[1].value("name", "") == "Multistrike" && three[2].value("name", "") == "Recuperation" &&
              drag.removeSupport(2) && three[1].value("name", "") == "Multistrike" && !three[2].is_object(),
          "removing a support empties only its slot");
    nlohmann::json gap = moved;
    SkillsEditor::normalize(gap, game.skills);
    check(!gap["skills"]["active"][4]["supports"][0].is_object() &&
              gap["skills"]["active"][4]["supports"][1].value("name", "") == "Multistrike",
          "an emptied slot stays empty when the build loads again");
    drag.selectSkillForTest("active", 0);
    auto& mainSupports = moved["skills"]["active"][0]["supports"];
    check(drag.removeSupport(3) && !mainSupports[3].is_object() &&
              mainSupports[4].value("name", "").ends_with("(Noble)"),
          "a support before a Noble can be removed; the Noble stays in its slot");
    // A build listing supports without slots fills slots 1, 2, 3 in order.
    nlohmann::json loose = moved;
    loose["skills"]["active"][3]["supports"] = nlohmann::json::array(
        {{{"name", "Multiple Projectiles"}}, {{"name", "Multistrike"}}, {{"name", "Recuperation"}}});
    SkillsEditor::normalize(loose, game.skills);
    const auto& packed = loose["skills"]["active"][3]["supports"];
    check(packed.size() == 5 && packed[0].is_object() && packed[1].is_object() && packed[2].is_object() &&
              !packed[3].is_object() && !packed[4].is_object(),
          "supports listed without slots fill the first ones");
    check(!drag.moveSkill("passive", 0, 0), "dropping a skill on its own slot does nothing");
}

// A support goes in any slot, whatever the ones before it hold (owner, 2027-01-01): Whirling Blade alone in slot 5 gives
// Whirlwind the Projectile tag, and Wind Projectiles then goes in another slot.
void checkAnySupportSlot(const tob::GameData& game) {
    const QString blade = "Whirlwind: Whirling Blade (Noble)", wind = "Wind Projectiles";
    nlohmann::json build = {{"skills", {{"main", "Whirlwind"}, {"active", {{{"name", "Whirlwind"}}}}}}};
    SkillsEditor editor(game.skills, game.traits);
    editor.setBuild(&build);
    editor.selectSkillForTest("active", 0);
    const nlohmann::json& list = build["skills"]["active"][0]["supports"];
    std::unique_ptr<SkillPicker> picker = editor.supportPicker(4);   // as a click on the empty slot 5
    const bool offered = picker->shownForTest().contains(blade) && !picker->shownForTest().contains(wind);
    picker->clickForTest(blade);
    const auto first = picker->placements();
    std::printf("    Whirling Blade alone: slot %d, +%.0f Energy\n", first.empty() ? 0 : first[0].slot + 1, first.empty() ? 0.0 : first[0].energy);
    picker->clickSlotForTest(1);   // in one go: slot 2 next, where the new tag's supports are
    const bool opened = picker->shownForTest().contains(wind);
    picker->clickForTest(wind);
    check(offered && opened && picker->canEquipForTest() && picker->placements().size() == 2,
          "the picker opened on slot 5 takes a Noble there first, then the supports its tag brings in");
    check(editor.applySupports(first) == 1 && list[4].value("name", "") == blade.toStdString() && !list[0].is_object() && !list[3].is_object(),
          "a support goes in slot 5 with the four before it empty");
    picker = editor.supportPicker(2);
    picker->clickForTest(wind);
    check(editor.applySupports(picker->placements()) == 1 && list[2].value("name", "") == wind.toStdString() && !list[0].is_object(),
          "a support goes in the empty slot clicked, not in the first free one");
    nlohmann::json again = build;
    SkillsEditor::normalize(again, game.skills);
    check(again["skills"] == build["skills"], "opening a build leaves its supports in their slots, empty ones between them");
    const QStringList places = editor.supportPicker(0)->stripForTest();
    check(places == QStringList({"-", "-", wind, "-", blade}), "the picker shows the supports in their slots");
}

// Changing a slot's skill (a player's request, 2027-01-01): every support stays in its slot just as it was, in one change; those
// the new skill cannot take are greyed out, as in game (owner), and do nothing. Grey is what the support picker would not offer.
void checkSkillSwap(const tob::GameData& game) {
    using nlohmann::json;
    const json restrain = {{"name", "Restrain"}, {"level", 15}}, seal = {{"name", "Seal Conversion"}, {"level", 7}, {"level_guessed", true}};
    const json medium = {{"name", "Activation Medium: Preparation"}, {"line_tiers", {"2", "1"}}, {"values", {7.0, 19.0}}};
    const json control = {{"name", "Control Spell"}, {"level", 3}}, multistrike = {{"name", "Multistrike"}, {"level", 12}};
    const json web = {{"name", "Chain Lightning: Web of Lightning (Magnificent)"}, {"stars", 4}, {"tier", "1"}};
    const json blade = {{"name", "Whirlwind: Whirling Blade (Noble)"}, {"stars", 2}}, wind = {{"name", "Wind Projectiles"}};
    const json aura = {{"name", "Aura Amplification"}}, none = nullptr, willpower = {{"name", "Willpower"}};
    json build;
    SkillsEditor editor(game.skills, game.traits);
    auto* note = editor.findChild<QLabel*>("lostSupports");
    if (!note) return check(false, "Skills tab: the line naming a support a trait's own replaced is there");
    int changes = 0;
    QObject::connect(&editor, &SkillsEditor::changed, [&changes] { ++changes; });
    // `skill` with `supports` in the slot, changed to `to`: all stay, those in the slots `grey` greyed out.
    auto swap = [&](const std::string& kind, int index, const char* skill, const json& supports, const char* to, const std::vector<int>& grey) {
        build = {{"skills", {{"main", ""}, {"active", json::array({none, none, none, none, none})}, {"passive", json::array({none, none, none, none})}}}};
        build["skills"][kind][index] = {{"name", skill}, {"supports", supports}};
        if (kind == "active" && index == 0) build["skills"]["main"] = skill;
        editor.setBuild(&build);
        const json before = build;
        editor.selectSkillForTest(kind, index);
        const auto greys = [&] {
            std::vector<int> out;
            for (int k = 0; k < 5; ++k)
                if (!editor.supportGreyReason(kind, index, k).isEmpty() && editor.supportGreyForTest(k)) out.push_back(k);
            return out;
        };
        const std::vector<int> atFirst = greys();   // Whirlwind, Channeled, takes no Multistrike
        changes = 0;
        const bool put = editor.setSkillAt(kind, index, to, 20);
        const json now = build["skills"][kind][index];
        const std::vector<int> shown = greys();
        const bool one = put && now.value("name", "") == to && changes == 1 && note->isHidden();
        // The calculation reads it as with those slots empty.
        json cleared = build;
        for (const int k : grey) cleared["skills"][kind][index]["supports"][k] = nullptr;
        const auto mods = [&](const json& b) { return tob::loadBuild(game, b).mods.mods().size(); };
        const bool idle = mods(build) == mods(cleared) && tob::buildDps(game, build) == tob::buildDps(game, cleared);
        bool asPicker = true;
        for (int k = 0; k < 5; ++k) {
            if (!supports[k].is_object()) continue;
            const json kept = build;   // the slot emptied: does the picker offer the support there?
            build["skills"][kind][index]["supports"][k] = nullptr;
            editor.selectSkillForTest(kind, index);
            std::unique_ptr<SkillPicker> picker = editor.supportPicker(k);
            picker->clickSlotForTest(k);
            if (!picker->shownForTest().contains(QString::fromStdString(supports[k].value("name", ""))) ) picker->clickSlotForTest(k);
            asPicker = asPicker && picker->shownForTest().contains(QString::fromStdString(supports[k].value("name", ""))) ==
                                       (std::find(grey.begin(), grey.end(), k) == grey.end());
            build = kept;
        }
        editor.setSkillAt(kind, index, skill, 20);   // and back: they work as before
        const bool again = build["skills"][kind][index]["supports"] == supports && greys() == atFirst;
        build = before;   // Undo: the build from before the one change
        editor.setBuild(&build);
        const std::string what = std::string(skill) + " -> " + to;
        std::cout << "    " << what << ": grey";
        for (const int k : shown) std::cout << " " << supports[k].value("name", "");
        std::cout << "\n";
        check(now["supports"] == supports && one, what + ": every support stays as it was, in one change");
        check(shown == grey && idle, what + ": the ones it cannot take are greyed out and do nothing");
        check(asPicker, what + ": what is not grey is what the support picker offers");
        check(again && build == before, what + ": back on the first skill they work as before");
    };
    swap("passive", 1, "Fearless", {restrain, seal, none, aura, none}, "Cruelty", {});
    swap("passive", 0, "Fearless", {restrain, seal, aura, none, none}, "Summon Thunder Magus", {2});
    swap("active", 0, "Chain Lightning", {medium, control, web, none, none}, "Homing Frost Bolt", {2});
    swap("active", 0, "Thunder Spike", {multistrike, willpower, none, none, none}, "Chain Lightning", {0});
    swap("active", 1, "Chain Lightning", {medium, control, web, none, none}, "Summon Machine Guard", {2});
    // Wind Projectiles was there only for the Projectile tag Whirling Blade gives.
    swap("active", 0, "Whirlwind", {wind, multistrike, none, none, blade}, "Thunder Spike", {0, 4});
    editor.setSkillAt("active", 0, "");
    const bool cleared = build["skills"]["active"][0].is_null();
    editor.setSkillAt("active", 0, "Chain Lightning", 20);
    check(cleared && build["skills"]["active"][0]["supports"] == json::array({none, none, none, none, none}),
          "an emptied slot loses its supports: the next skill starts with none");
}

// A skill the worn weapon cannot use, and a passive that is not enabled, are greyed out with the game's mark (owner's
// screenshots, 2027-01-01): with a hammer Spiral Strike is, Hammer of Ash is not, and its supports keep their colours.
void checkGreySkills(const Selftest& self) {
    const tob::GameData& game = self.game;
    nlohmann::json build = {{"skills", {{"main", "Hammer of Ash"},
                                        {"active", {{{"name", "Hammer of Ash"}, {"supports", {{{"name", "Quick Mobility"}}, {{"name", "Raging Slash"}}, {{"name", "Willpower"}}}}}, nullptr, {{"name", "Spiral Strike"}, {"supports", {{{"name", "Quick Mobility"}}}}}}},
                                        {"passive", {{{"name", "Fearless"}, {"enabled", false}}, {{"name", "Cruelty"}, {"enabled", true}}}}}},
                            {"items", {{{"slot", "Main Hand"}, {"name", "Test Hammer"}, {"type", "One-Handed Hammer"}, {"lines", nlohmann::json::array()}}}}};
    SkillsEditor editor(game.skills, game.traits);
    editor.setHeldTypes([&game](const nlohmann::json& b) { return tob::heldTypes(game, b); });
    editor.setBuild(&build);
    editor.selectSkillForTest("active", 2);
    const auto grey = [&](const std::string& kind, int i) { return editor.skillGreyForTest(kind, i) && !editor.skillGreyReason(kind, i).isEmpty(); };
    check(!grey("active", 0) && grey("active", 2) && !editor.supportGreyForTest(0), "with a hammer Spiral Strike is greyed out, not its supports, nor Hammer of Ash");
    check(grey("passive", 0) && !grey("passive", 1), "a passive skill that is not enabled is greyed out");
    std::cout << "    " << editor.skillGreyReason("active", 2).toStdString() << "\n";
    const auto dpsWith = [&](const char* main, const char* type, const char* medium = "") {
        nlohmann::json b = build;
        b["skills"]["main"] = main;
        b["items"][0]["type"] = type;
        b["items"][0]["lines"] = {"100 - 200 Physical Damage", "500 Critical Strike Rating", "1.5 Attack Speed"};
        b["skills"]["active"][2]["supports"] = {{{"name", medium}}};
        return mainSkillDps(game, b);
    };
    check(dpsWith("Spiral Strike", "One-Handed Hammer", "Activation Medium: Rhythm") > 0.0, "on an Activation Medium that triggers it it deals damage");
    check(dpsWith("Spiral Strike", "One-Handed Hammer") == 0.0 && dpsWith("Spiral Strike", "One-Handed Sword") > 0.0 &&
              dpsWith("Hammer of Ash", "One-Handed Hammer") > 0.0, "a skill the weapon cannot use has 0 DPS, and its DPS with one it can");
    if (const char* shot = env("TOB_GREY_SHOT")) {
        setSkillIconDir(self.iconDir);
        editor.setStyleSheet(theme::styleSheet(theme::current(), theme::Shape::Soft));
        editor.selectSkillForTest("active", 0);   // Raging Slash does not fit it
        editor.resize(1300, 760);
        editor.show();
        QApplication::processEvents();
        editor.grab().save(shot);
    }
    auto* hand = editor.findChild<QCheckBox*>("handCast_2");
    auto* usable = editor.findChild<QCheckBox*>("handCast_0");
    check(hand && !hand->isEnabled() && !hand->isChecked() && !build["skills"]["active"][2].contains("hand_cast") && usable->isEnabled() && usable->isChecked(),
          "its Hand Cast box is off and greyed out, the build's own setting kept");
    build["items"][0]["type"] = "One-Handed Sword";   // another tab's edit: seen with the next recalculation
    editor.setSkillLevels({});
    check(!grey("active", 0) && !grey("active", 2), "with a sword both are in colour again");
    build["items"] = nlohmann::json::array();
    editor.setSkillLevels({});
    check(!grey("active", 2), "with no weapon yet no skill is greyed out");
}

// The slot's Full DPS and Enabled ticks stay as they were (owner, 2027-01-01), on or off; an emptied slot starts afresh.
void checkSkillSwapTicks(const tob::GameData& game) {
    nlohmann::json build = {{"skills", {{"main", "Chain Lightning"},
                                        {"active", {{{"name", "Chain Lightning"}}, {{"name", "Thunder Spike"}, {"full_dps", true}}, {{"name", "Aim"}}}},
                                        {"passive", {{{"name", "Fearless"}, {"enabled", false}},
                                                     {{"name", "Cruelty"}, {"enabled", true}},
                                                     {{"name", "Summon Thunder Magus"}, {"enabled", true}, {"full_dps", true}}}}}}};
    SkillsEditor editor(game.skills, game.traits);
    editor.setBuild(&build);
    const nlohmann::json& active = build["skills"]["active"];
    const nlohmann::json& passive = build["skills"]["passive"];
    editor.setSkillAt("active", 1, "Homing Frost Bolt", 20);
    editor.setSkillAt("active", 2, "Whirlwind", 20);
    auto* box = editor.findChild<QCheckBox*>("fullDps_1");
    check(active[1].value("name", "") == "Homing Frost Bolt" && active[1].value("full_dps", false) && box && box->isChecked() &&
              active[2].value("name", "") == "Whirlwind" && !active[2].contains("full_dps"),
          "a skill swap leaves the slot's Full DPS tick as it was");
    editor.setSkillAt("passive", 0, "Spell Amplification", 20);
    editor.setSkillAt("passive", 1, "Steadfast", 20);
    check(passive[0].value("name", "") == "Spell Amplification" && !passive[0].value("enabled", true) &&
              passive[1].value("name", "") == "Steadfast" && passive[1].value("enabled", false),
          "an aura swap leaves the slot's Enabled tick as it was");
    editor.setSkillAt("passive", 2, "Summon Fire Magus", 20);
    const bool magus = passive[2].value("full_dps", false);
    editor.setSkillAt("passive", 2, "Swiftness", 20);
    check(magus && passive[2].value("name", "") == "Swiftness" && !passive[2].contains("full_dps"),
          "Full DPS stays from one Spirit Magus to another, not on an aura, which has no such box");
    editor.setSkillAt("passive", 0, "");
    editor.setSkillAt("passive", 0, "Fearless", 20);
    check(passive[0].value("enabled", false), "a skill put in an emptied slot is enabled");
}

// The same with a hero trait's Clockwork Core in slot 2: it is the trait's, so it follows the trait's own rule and is never
// named as lost; a support of yours it takes the place of is.
void checkSkillSwapTrait(const Selftest& self) {
    const tob::GameData& game = self.game;
    nlohmann::json build = readJson(self.dataDir / "builds" / "youga_ultimate_one.json");
    SkillsEditor editor(game.skills, game.traits);
    editor.setBuild(&build);
    auto* note = editor.findChild<QLabel*>("lostSupports");
    const nlohmann::json& slot = build["skills"]["active"][0];
    editor.setSkillAt("active", 0, "Thunder Spike", 20);
    const bool gone = note && !slot["supports"][1].is_object() && note->isHidden();
    build["skills"]["active"][0]["supports"] = {nullptr, {{"name", "Willpower"}}, nullptr, nullptr, nullptr};
    editor.setSkillAt("active", 0, "Chain Lightning", 20);
    check(gone && slot["supports"][1].value("name", "") == "Clockwork Core" && slot["supports"][1].value("trait", false) &&
              !note->isHidden() && note->text().contains("Willpower"),
          "a trait's Clockwork Core comes and goes with the main skill; a support it replaces is named");
}

// Immolating World puts True Flame Immolation in slot 1 (owner, 2026-10-28), keeping the slot's supports, and only
// the item does: no picker lists it.
void checkImmolatingWorld(const Selftest& self) {
    const tob::GameData& game = self.game;
    nlohmann::json granted = {
        {"skills", {{"main", "Homing Frost Bolt"},
                    {"active", {{{"name", "Homing Frost Bolt"}, {"supports", {{{"name", "Overload"}}}}}}}}},
        {"items", {{{"slot", "Amulet"}, {"name", "Immolating World"},
                    {"lines", {"Replaces the Main Skill with Lv. 23 True Flame Immolation"}}}}}};
    SkillsEditor::normalize(granted, game.skills);
    const auto& first = granted["skills"]["active"][0];
    check(first.value("name", "") == "True Flame Immolation" && first.value("level", 0) == 23 &&
              first.value("granted_by", "") == "Immolating World" && granted["skills"]["main"] == "True Flame Immolation" &&
              first["supports"][0].value("name", "") == "Overload",
          "an item that replaces the main skill puts its skill in slot 1, with the slot's supports");
    {   // what an item or a trait gives stays put (owner, 2026-11-02)
        nlohmann::json locked = granted;
        locked["skills"]["active"][1] = {{"name", "Chromatic Shot"},
                                         {"supports", {{{"name", "Overload"}}, {{"name", "Mass Effect"}, {"trait", true}}}}};
        SkillsEditor given(game.skills, game.traits);
        given.setBuild(&locked);
        const bool skillHeld = given.skillLocked("active", 0) && !given.skillLocked("active", 1) &&
                               !given.setSkillAt("active", 0, "Chromatic Shot") && !given.moveSkill("active", 0, 1) &&
                               locked["skills"]["active"][0].value("name", "") == "True Flame Immolation";
        given.selectSkillForTest("active", 1);
        std::unique_ptr<SkillPicker> picker = given.supportPicker(1);
        const QStringList strip = picker ? picker->stripForTest() : QStringList();
        if (picker) picker->clickSlotForTest(1);   // a trait's slot takes no click
        const bool supportHeld = !given.canRemoveSupport(1) && !given.removeSupport(1) && given.canRemoveSupport(0) &&
                                 picker && strip[1] == "Mass Effect" && picker->stripForTest() == strip &&
                                 given.applySupports({{1, 0.0, "Overload"}}) == 0 &&
                                 locked["skills"]["active"][1]["supports"][1].value("name", "") == "Mass Effect";
        check(skillHeld && supportHeld,
              "a skill an item gives and a support a trait places are not replaced, removed or moved");
    }
    granted["items"] = nlohmann::json::array();
    check(SkillsEditor::applyGrantedMain(granted, game.skills) &&
              granted["skills"]["active"][0].value("name", "x").empty() && granted["skills"]["main"] == "",
          "taking the item off empties slot 1");
    const auto* card = game.skills.contains("True Flame Immolation") ? &game.skills["True Flame Immolation"] : nullptr;
    check(card && card->contains("granted_by") && card->value("id", 0) == 7352,
          "True Flame Immolation is in the skill data (game id 7352), marked as granted by an item");
}

// Necklace of Firebird puts Barrier Burst in slot 1 the same way, and the build then bursts (owner, 2026-12-29).
void checkBarrierBurst(const Selftest& self) {
    const tob::GameData& game = self.game;
    nlohmann::json build = {
        {"character", {{"level", 87}}},
        {"skills", {{"main", ""}, {"active", nlohmann::json::array()}}},
        {"extra_lines", {"Takes 10 True Damage every 0.1s", "Gains Barrier every 1s"}},
        {"items", {{{"slot", "Amulet"}, {"name", "Necklace of Firebird"},
                    {"lines", {"When you have a Barrier, triggers the Main Skill upon taking damage, then removes Barrier",
                               "Replaces the Main Skill with Lv. 20 Barrier Burst"}}}}}};
    SkillsEditor::normalize(build, game.skills);
    const auto& first = build["skills"]["active"][0];
    check(first.value("name", "") == "Barrier Burst" && first.value("level", 0) == 20 && first.value("granted_by", "") == "Necklace of Firebird",
          "Necklace of Firebird puts Barrier Burst in slot 1");
    check(mainSkillDps(game, build) > 0.0, "Barrier Burst deals damage from the skill data's own card");
    // Only the necklace's trigger casts it: its Hand Cast box is off and greyed out, also where the skill before it had the box off,
    // and comes back with a skill you cast (owner, 2026-12-29).
    build["skills"]["active"][0]["hand_cast"] = false;
    SkillsEditor::normalize(build, game.skills);
    check(!build["skills"]["active"][0].contains("hand_cast"), "Barrier Burst drops the Hand Cast box's old setting");
    SkillsEditor tab(game.skills, game.traits);
    tab.setBuild(&build);
    auto* hand = tab.findChild<QCheckBox*>("handCast_0");
    check(hand && !hand->isEnabled() && !hand->isChecked() && hand->toolTip().contains("Necklace of Firebird"), "Barrier Burst's Hand Cast box is off and greyed out");
    nlohmann::json plain = {{"skills", {{"main", "Homing Frost Bolt"}, {"active", {{{"name", "Homing Frost Bolt"}}}}}}};
    SkillsEditor::normalize(plain, game.skills);
    tab.setBuild(&plain);
    check(hand && hand->isEnabled() && hand->isChecked(), "another main skill's Hand Cast box works as before");
}

// The Scent Bottles' Ingredients (Sage), on the Hero page's Scent Bottle tab (owner, 2026-10-31): two from Licorice
// Note and one from Pungent Stimulant Salt on the Basic Scent Bottle (the second active slot's Elixir); the engine
// reads their effects at the trait levels.
void checkScentBottles(const Selftest& self) {
    const CraftData& data = self.data;
    const tob::GameData& game = self.game;
    nlohmann::json sage = {{"traits", {{"tree", "Licorice_Note"},
                                       {"nodes", {{{"name", "Licorice Note"}, {"level", 1}},
                                                  {{"name", "Pungent Stimulant Salt"}, {"level", 3}}}}}},
                           {"hero_memories", {{{"slot", "Origin"}, {"name", "Memory of Origin"}, {"lines", nlohmann::json::array()},
                                               {"trait_level_bonus", 3}}}},
                           {"skills", {{"main", "Homing Frost Bolt"},
                                       {"active", {{{"name", "Homing Frost Bolt"}}, {{"name", "Scorpion Stinger Distillate"}}}}}}};
    HeroEditor sageHero(game.traits, data.crafting);
    sageHero.setSkills(game.skills);
    sageHero.setBuild(&sage);
    const auto bottleSlots = sageHero.ingredientSlots("basic");
    // Three options a slot, one kind each (owner, 2026-10-31): Licorice Note's Damage and Defense Ingredients, then
    // Pungent Stimulant Salt's Functional ones.
    check(bottleSlots.size() == 3 && bottleSlots[0] == QStringList({"Razor Leaf", "Twinspine Flower", "Scattered Spore"}) &&
              bottleSlots[1] == QStringList({"Resilient Moss", "Spectral Stamen", "Prismatic Vine"}) &&
              bottleSlots[2] == QStringList({"Husk", "Sword Lily Leaf", "Tumbleweed Seed"}) &&
              sageHero.ingredientSlots("special").empty(),
          "the Basic Scent Bottle's slots: Damage, Defense, then Functional Ingredients, three each");
    sageHero.pickIngredient("basic", 0, "Scattered Spore");
    sageHero.pickIngredient("basic", 2, "Husk");
    const nlohmann::json ingredients = sage["skills"]["active"][1].value("ingredients", nlohmann::json::array());
    check(ingredients == nlohmann::json::array({"Scattered Spore", "", "Husk"}), "picked Ingredients are saved on the Elixir");
    const tob::BuildState state = tob::loadBuild(game, sage);
    check(state.elixirs.size() == 1 && state.elixirs[0].scentBottle && state.elixirs[0].sporeValue == 5.0 &&
              state.elixirs[0].huskProgress == 5.0,
          "the engine reads Scattered Spore (+5%) and Husk (5 progress) at the trait levels");
    // Licorice Tincture Blend's Special Scent Bottle: its own Ingredient and Pungent Stimulant Salt's ("any Scent
    // Bottle"); the Basic one keeps its three.
    sage["traits"]["nodes"].push_back({{"name", "Licorice Tincture Blend"}, {"level", 3}});
    const auto special = sageHero.ingredientSlots("special");
    check(special.size() == 2 && special[0].contains("Husk") && special[1].contains("Pixie Tear") &&
              sageHero.ingredientSlots("basic").size() == 3,
          "the Special Scent Bottle has its own Ingredient slot and Pungent Stimulant Salt's");
}

// The Magnificent and Noble supports of a kind of skill (owner, 2026-12-26: Modularization: Shared Burden and Sever were not
// in a Module's picker): the seven Modularization ones on a Module, Synthetic Troop: Force Field on the troops too, none of
// them on another skill.
void checkSharedCanvasSupports(const Selftest& self) {
    const char* plain[] = {"Quick Decision", "Critical Strike Rating Increase", "Critical Strike Damage Increase", "Cooperation"};
    auto offered = [&](const std::string& skill, int slot) {   // with every slot before it filled
        nlohmann::json supports = nlohmann::json::array();
        for (int k = 0; k < slot; ++k) supports.push_back({{"name", plain[k]}});
        nlohmann::json build = {{"skills", {{"main", skill}, {"active", {{{"name", skill}, {"supports", supports}}}}}}};
        SkillsEditor tab(self.game.skills, self.game.traits);
        tab.setBuild(&build);
        tab.selectSkillForTest("active", 0);
        const std::unique_ptr<SkillPicker> picker = tab.supportPicker(slot);
        QStringList out;
        for (const QString& n : picker ? picker->shownForTest() : QStringList())
            if (n.startsWith("Modularization:") || n.startsWith("Synthetic Troop:")) out << n.section(": ", 1).section(" (", 0, 0);
        out.sort();
        return out.join(", ");
    };
    const QString third = offered("Module: Ratlin Stormer Captain", 2), fifth = offered("Module: Ratlin Stormer Captain", 4);
    std::printf("    Module, slot 3: %s; slot 5: %s\n", qPrintable(third), qPrintable(fifth));
    check(third == "Cluster, Force Field, Resonance, Shared Burden" && fifth == "Calibrate, Compress, Sever, Superconductivity",
          "a Module's picker offers the Modularization supports, Magnificent in slot 3 and Noble in slot 5");
    check(offered("Summon Machine Guard", 2) == "Force Field" && offered("Summon Machine Guard", 4).isEmpty() &&
              offered("Ice Bond", 2).isEmpty() && offered("Ice Bond", 4).isEmpty() && offered("Summon Thunder Magus", 4).isEmpty(),
          "other skills are not offered the Modularization supports; a Synthetic Troop skill its Force Field");
}

// A Precise Focus skill takes the plain one's Magnificent and Noble supports (a player's build, 2026-12-30: none were offered).
void checkPreciseCanvasSupports(const Selftest& self) {
    const char* plain[] = {"Focus Acceleration", "Elemental Fusion", "Critical Strike Damage Increase", "Restrain"};
    auto offered = [&](const std::string& skill, int slot) {
        nlohmann::json supports = nlohmann::json::array();
        for (int k = 0; k < slot; ++k) supports.push_back({{"name", plain[k]}});
        nlohmann::json build = {{"skills", {{"main", ""}, {"active", nlohmann::json::array()}, {"passive", {{{"name", skill}, {"supports", supports}}}}}}};
        SkillsEditor tab(self.game.skills, self.game.traits);
        tab.setBuild(&build);
        tab.selectSkillForTest("passive", 0);
        const std::unique_ptr<SkillPicker> picker = tab.supportPicker(slot);
        QStringList out;
        for (const QString& n : picker ? picker->shownForTest() : QStringList())
            if (n.endsWith("(Magnificent)") || n.endsWith("(Noble)")) out << n.section(" (", 0, 0);
        out.sort();
        return out.join(", ");
    };
    for (const std::string precise : {"", "Precise: "}) {
        check(offered(precise + "Acuteness Focus", 2) == "Acuteness Focus: Piercing Agony, Acuteness Focus: Sharpening" &&
                  offered(precise + "Acuteness Focus", 4) == "Acuteness Focus: Dull Pain, Acuteness Focus: Remaining Strength",
              qPrintable(QString::fromStdString(precise + "Acuteness Focus is offered its Magnificent and Noble supports, no other's")));
        check(offered(precise + "Thunder Focus", 2) == "Thunder Focus: Haste, Thunder Focus: Quickstep" &&
                  offered(precise + "Thunder Focus", 4) == "Thunder Focus: Overflow, Thunder Focus: Tremor",
              qPrintable(QString::fromStdString(precise + "Thunder Focus is offered its Magnificent and Noble supports, no other's")));
    }
}

// Rumbling Thunder gives Thunder Spike the Mobility tag (owner, 2026-12-26): the picker offers the Mobility supports as soon
// as it is picked or the opened slot is another than its own, and takes them out again with it.
void checkPickerTagChange(const Selftest& self) {
    const QString rumbling = "Thunder Spike: Rumbling Thunder (Noble)", quick = "Quick Mobility";
    nlohmann::json supports = nlohmann::json::array();
    for (const char* n : {"Quick Decision", "Critical Strike Rating Increase", "Critical Strike Damage Increase"}) supports.push_back({{"name", n}});
    nlohmann::json build = {{"skills", {{"main", "Thunder Spike"}, {"active", {{{"name", "Thunder Spike"}, {"supports", supports}}}}}}};
    SkillsEditor tab(self.game.skills, self.game.traits);
    tab.setBuild(&build);
    tab.selectSkillForTest("active", 0);
    {
        const std::unique_ptr<SkillPicker> picker = tab.supportPicker(3);
        const bool before = picker->shownForTest().contains(quick);
        picker->clickSlotForTest(4);
        picker->clickForTest(rumbling);
        picker->clickSlotForTest(3);
        const bool with = picker->shownForTest().contains(quick) && picker->shownForTest().contains("Magic Dash");
        picker->clickForTest(quick);
        const QString queued = picker->stripForTest().join(", ");
        picker->clickSlotForTest(4);
        picker->clickForTest(rumbling);   // a second click undoes it
        const QStringList strip = picker->stripForTest();
        std::printf("    %s; then %s (%s)\n", qPrintable(queued), qPrintable(strip.join(", ")), qPrintable(picker->noteForTest()));
        check(!before && with && queued.endsWith(quick + ", " + rumbling), "Rumbling Thunder picked brings the Mobility supports into the picker");
        check(strip.size() == 5 && strip[3] == "-" && strip[4] == "-" && !picker->noteForTest().isEmpty() &&
                  !picker->shownForTest().contains(quick),
              "undoing it takes them out, a picked one too");
    }
    build["skills"]["active"][0]["supports"].push_back(nullptr);
    build["skills"]["active"][0]["supports"].push_back({{"name", rumbling.toStdString()}});
    tab.setBuild(&build);
    tab.selectSkillForTest("active", 0);
    const std::unique_ptr<SkillPicker> own = tab.supportPicker(4);   // opened on Rumbling Thunder itself
    const bool inPlace = own->shownForTest().contains(quick);
    own->clickSlotForTest(3);
    check(!inPlace && own->shownForTest().contains(quick) && tab.supportPicker(3)->shownForTest().contains(quick),
          "with it equipped the other slots offer them, its own does not");
}

// A Synthetic Troop Module's affixes: two pickers (three on an Ultimate Module); a game import's ids are named.
void checkModuleAffixes(const Selftest& self) {
    const tob::GameData& game = self.game;
    nlohmann::json troop = {{"skills", {{"main", "Homing Frost Bolt"},
                                        {"active", {{{"name", "Homing Frost Bolt"}},
                                                    {{"name", "Module: Ratlin Stormer Captain"},
                                                     {"module_affix_ids", {772000021, 772000018}}}}}}}};
    SkillsEditor troopTab(game.skills, game.traits);
    troopTab.setModuleAffixes(game.moduleAffixes);
    troopTab.setBuild(&troop);
    check(troop["skills"]["active"][1].value("module_affixes", nlohmann::json::array()) ==
              nlohmann::json::array({"Resistance Protocol", "Haste Protocol"}),
          "the log's Module affix ids 772000021 and 772000018 are Resistance Protocol and Haste Protocol");
    troopTab.selectSkillForTest("active", 1);
    auto* box = troopTab.findChild<QGroupBox*>("moduleAffixes");
    auto picks = box ? box->findChildren<QComboBox*>() : QList<QComboBox*>();
    picks.removeIf([](const QComboBox* c) { return c->objectName() == "moduleVariant"; });
    check(box && !box->isHidden() && picks.size() == 2 && picks[0]->currentText() == "Resistance Protocol" &&
              picks[1]->findText("Aura Overwrite: Charged Flames") < 0,
          "a Module shows its two affixes; Aura Overwrites only on an Ultimate Module");
    const tob::BuildState state = tob::loadBuild(game, troop);
    bool resist = false;
    for (const auto& l : state.lines)
        resist = resist || (l.source == "Module: Resistance Protocol" && l.ok && !l.inert);
    check(resist, "Resistance Protocol's +10% Elemental Resistance reaches you");

    // Module variants (alpha tester, 2026-11-07): the game ids of Punisher's normal (7249), Ultimate (7315) and
    // Single-affix (7337) Modules all import, with their variant; the Skills tab shows 2, 3 and 1 affix pickers.
    const std::string variantLog = "ItemChange@ Add Id=7249_a BagNum=0 in PageId=-6 SlotId=1\n"
                                   "ItemChange@ Add Id=7315_b BagNum=0 in PageId=-6 SlotId=2\n"
                                   "ItemChange@ Add Id=7337_c BagNum=0 in PageId=-6 SlotId=3\n";
    const auto variants = gamelog::importCharacter(variantLog, game.skills, nlohmann::json::array(), game.traits, nlohmann::json::object());
    const nlohmann::json& got = variants.skills["active"];
    bool allNamed = true;
    for (int i = 0; i < 3; ++i) allNamed = allNamed && got[i].is_object() && got[i].value("name", "") == "Module: Punisher";
    check(allNamed && !got[0].contains("module_ultimate") && !got[0].contains("module_single") && got[1].value("module_ultimate", false) &&
              got[2].value("module_single", false),
          "a Module's normal, Ultimate and Single-affix ids (7249, 7315, 7337) import as Punisher with its variant");
    nlohmann::json variantBuild = {{"skills", {{"main", "Module: Punisher"}, {"active", got}}}};
    SkillsEditor variantTab(game.skills, game.traits);
    variantTab.setModuleAffixes(game.moduleAffixes);
    variantTab.setBuild(&variantBuild);
    // Each slot's pickers as its own variant has them (the tab may put the main skill's copy first).
    std::vector<int> pickers, wanted;
    for (int i = 0; i < 3; ++i) {
        variantTab.selectSkillForTest("active", i);
        auto* moduleBox = variantTab.findChild<QGroupBox*>("moduleAffixes");
        auto boxes = moduleBox ? moduleBox->findChildren<QComboBox*>() : QList<QComboBox*>();
        boxes.removeIf([](const QComboBox* c) { return c->objectName() == "moduleVariant"; });
        pickers.push_back(moduleBox ? static_cast<int>(boxes.size()) : -1);
        const nlohmann::json& m = variantBuild["skills"]["active"][i];
        wanted.push_back(m.value("module_ultimate", false) ? 3 : m.value("module_single", false) ? 1 : 2);
    }
    std::vector<int> sorted = pickers;
    std::sort(sorted.begin(), sorted.end());
    check(pickers == wanted && sorted == std::vector<int>{1, 2, 3},
          "the Skills tab shows 2, 3 and 1 affix pickers on a normal, Ultimate and Single-affix Module");
    bool everyModule = true;
    for (const auto& [name, card] : game.skills.items())
        if (name.starts_with("Module:")) {
            const nlohmann::json ids = card.value("variant_ids", nlohmann::json::object());
            everyModule = everyModule && ids.value("ultimate", 0LL) == card.value("id", 0LL) + 66 && ids.value("single", 0LL) == card.value("id", 0LL) + 88;
        }
    check(everyModule, "every Module has its Ultimate (id + 66) and Single-affix (id + 88) ids");
}

// Skills move into the game's slots without changing DPS; canvas supports go to their slots.
void checkSkillSlots(const Selftest& self) {
    const tob::GameData& game = self.game;
    const double before = self.yougaDps;
    nlohmann::json build = readJson(self.dataDir / "builds" / "youga_ultimate_one.json");
    SkillsEditor::normalize(build, game.skills);
    const nlohmann::json mainSupports = build["skills"]["active"][0]["supports"];
    // Youga's "I Am the Ultimate One" puts Clockwork Core in the main skill's second support slot.
    build["skills"]["active"][0]["supports"][1] = {{"name", "Multiple Projectiles"}};
    check(SkillsEditor::applyTraitSupports(build, game.skills, game.traits), "trait restores Clockwork Core");
    check(build["skills"]["active"][0]["supports"][1].value("name", "") == "Clockwork Core", "Clockwork Core in slot 2");
    {   // Vendetta's Sting puts Vendetta, fixed at level 20, in the third active slot; another tree takes it out (owner,
        // 2026-11-08).
        nlohmann::json erika = {{"skills", {{"main", "Frost Spike"}, {"active", {{{"name", "Frost Spike"}}, nullptr, {{"name", "Frost Terra"}}}}}},
                                {"traits", {{"tree", "Vendettas_Sting"}, {"nodes", nlohmann::json::array()}}}};
        const bool placed = SkillsEditor::applyTraitSupports(erika, game.skills, game.traits);
        const auto& third = erika["skills"]["active"][2];
        const bool vendetta = third.value("name", "") == "Vendetta" && third.value("level", 0) == 20 && third.value("fixed_level", false) &&
                              third.value("trait", false);
        const bool again = !SkillsEditor::applyTraitSupports(erika, game.skills, game.traits);
        // Swift Stalk: Endless Vendetta in its place.
        erika["traits"]["nodes"] = {{{"name", "Swift Stalk"}, {"level", 1}}};
        const bool swapped = SkillsEditor::applyTraitSupports(erika, game.skills, game.traits) &&
                             erika["skills"]["active"][2].value("name", "") == "Endless Vendetta";
        erika["traits"]["nodes"] = nlohmann::json::array();
        SkillsEditor::applyTraitSupports(erika, game.skills, game.traits);
        check(swapped && erika["skills"]["active"][2].value("name", "") == "Vendetta", "Swift Stalk swaps Vendetta for Endless Vendetta");
        erika["traits"]["tree"] = "Lightning_Shadow";
        SkillsEditor::applyTraitSupports(erika, game.skills, game.traits);
        check(placed && vendetta && again && erika["skills"]["active"][2].is_null(),
              "Vendetta's Sting places Vendetta in the third active slot, and another tree takes it out");
    }
    {   // Tangles go on spells, not channelled, sentry, Terra, defensive or buff ones (owner).
        nlohmann::json other = build;
        other["skills"]["active"][0]["name"] = "Frost Terra";
        SkillsEditor::applyTraitSupports(other, game.skills, game.traits);
        const bool removed = !other["skills"]["active"][0]["supports"][1].is_object();
        other["skills"]["active"][0]["name"] = "Lightning Beam";   // a beam that is not channelled
        SkillsEditor::applyTraitSupports(other, game.skills, game.traits);
        check(removed && other["skills"]["active"][0]["supports"][1].value("name", "") == "Clockwork Core",
              "a Terra spell cannot be tangled, a non-channelled beam can");
    }
    build["skills"]["active"][0]["supports"] = mainSupports;
    const double slotted = mainSkillDps(game, build);
    const auto& hfb = build["skills"]["active"][0];
    std::cout << "Homing Frost Bolt support slots:";
    for (const auto& s : hfb["supports"]) std::cout << " [" << (s.is_object() ? s.value("name", "") : "-") << "]";
    std::cout << "\n";
    check(hfb.value("name", "") == "Homing Frost Bolt", "main skill in slot 1");
    check(hfb["supports"].size() == 5, "5 support slots");
    check(hfb["supports"][2].value("name", "") == "Homing Frost Bolt: Frost Barb (Magnificent)", "Magnificent in slot 3");
    check(hfb["supports"][4].value("name", "") == "Homing Frost Bolt: Deep Chill (Noble)", "Noble in slot 5");
    check(build["skills"]["active"][1]["supports"][0].value("name", "") == "Activation Medium: Preparation",
          "Activation Medium in slot 1");
    check(std::abs(slotted - before) <= before * 1e-9, "same DPS after slotting skills");

    {   // Settings > Default roll: a new Activation Medium's and canvas support's lines start at it.
        nlohmann::json b = build;
        SkillsEditor tab(game.skills, game.traits);
        tab.setBuild(&b);
        tab.selectSkillForTest("active", 0);
        const std::vector<SkillPicker::Placement> medium = {{0, 0.0, "Activation Medium: Preparation"}};
        const auto& sup = b["skills"]["active"][0]["supports"][0];
        tab.applySupports(medium);
        const bool top = sup.is_object() && !sup.contains("values");
        const std::vector<std::string> best = tob::activationMediumLines(game.skills["Activation Medium: Preparation"], sup);
        defaultroll::setPercent(0);
        tab.applySupports(medium);
        check(top && sup.contains("values") && !sup["values"].empty() &&
                  tob::activationMediumLines(game.skills["Activation Medium: Preparation"], sup) != best,
              "a new Activation Medium starts at the default roll");
        defaultroll::setPercent(100);
    }
    {   // Each medium line has its own tier box (owner); changing one keeps the other line's roll.
        nlohmann::json mediumBuild = build;
        SkillsEditor mediumTab(game.skills, game.traits);
        mediumTab.setBuild(&mediumBuild);
        mediumTab.selectSkillForTest("active", 1);
        mediumTab.selectSupportForTest(0);
        auto tierBoxes = [&] {
            std::vector<QComboBox*> out;
            for (QGroupBox* g : mediumTab.findChildren<QGroupBox*>())
                if (g->title() == "Activation Medium: Preparation")
                    for (QComboBox* c : g->findChildren<QComboBox*>())
                        if (c->findData("cooldown") < 0 && !c->isHidden()) out.push_back(c);
            return out;
        };
        const nlohmann::json& prep = mediumBuild["skills"]["active"][1]["supports"][0];
        auto boxes = tierBoxes();
        check(boxes.size() == 2, "Preparation shows a tier box for its trigger line and one for its bonus");
        if (boxes.size() == 2) {
            boxes[0]->setCurrentIndex(boxes[0]->findData("2"));
            QApplication::processEvents();   // the old boxes go with deleteLater
            const nlohmann::json first = prep;
            boxes = tierBoxes();
            if (boxes.size() == 2) boxes[1]->setCurrentIndex(boxes[1]->findData("1"));
            QApplication::processEvents();
            std::cout << "    medium after trigger T2: " << first.dump() << "\n    then bonus T1: " << prep.dump() << "\n";
            check(first.value("line_tiers", nlohmann::json()) == nlohmann::json::array({"2", "0"}) &&
                      first.value("values", nlohmann::json()) == nlohmann::json::array({7.0, 25.0}) &&
                      prep.value("line_tiers", nlohmann::json()) == nlohmann::json::array({"2", "1"}) &&
                      prep.value("values", nlohmann::json()) == nlohmann::json::array({7.0, 19.0}),
                  "a medium line's tier changes on its own; the other line keeps its roll");
        }
    }
}

} // namespace

// Knowledgeable lets Focus Skills in the Active slots, the main skill's too (owner, 2027-01-02).
void checkFocusInActive(const tob::GameData& game) {
    nlohmann::json build = {{"skills", {{"main", "Hammer of Ash"},
                                        {"active", {{{"name", "Hammer of Ash"}}, nullptr, {{"name", "Aim"}}}},
                                        {"passive", {{{"name", "Thunder Focus"}, {"enabled", true}}}}}}};
    bool talent = false;
    SkillsEditor editor(game.skills, game.traits);
    editor.setFocusInActive([&talent] { return talent; });
    editor.setBuild(&build);
    check(!editor.skillPicker("active", 1)->shownForTest().contains("Ice Focus"), "without Knowledgeable an Active slot offers no Focus Skill");
    talent = true;
    editor.setSkillLevels({});
    const QStringList offered = editor.skillPicker("active", 1)->shownForTest();
    check(offered.contains("Ice Focus") && !offered.contains("Thunder Focus") && !offered.contains("Cruelty"),
          "with it every Focus Skill but the one in a Passive slot, and no other Passive skill");
    check(editor.skillPicker("active", 0)->shownForTest().contains("Ice Focus"), "the main skill's slot offers them too");
    check(editor.setSkillAt("active", 1, "Ice Focus", 20) && build["skills"]["active"][1].value("name", "") == "Ice Focus", "a pick puts it in the slot");
    check(!editor.skillPicker("passive", 1)->shownForTest().contains("Ice Focus"), "a Passive slot then does not offer it again");
    check(editor.moveSkill("active", 1, 0) && build["skills"]["main"] == "Ice Focus" && build["skills"]["active"][1].value("full_dps", false),
          "moved to the first slot it is the main skill, and the one it changed places with is ticked for Full DPS");
    check(editor.moveSkill("active", 0, 1) && build["skills"]["main"] == "Hammer of Ash" && editor.moveSkill("active", 1, 3), "and back");
    auto* full = editor.findChild<QCheckBox*>("fullDps_3");
    auto* hand = editor.findChild<QCheckBox*>("handCast_3");
    check(full && hand && !full->isEnabled() && !full->isChecked() && !hand->isEnabled() && !hand->isChecked(), "its Full DPS and Hand Cast boxes are off");
    check(!editor.skillGreyForTest("active", 3), "it is in colour");
    talent = false;
    editor.setSkillLevels({});
    check(editor.skillGreyForTest("active", 3) && build["skills"]["active"][3].value("name", "") == "Ice Focus", "without Knowledgeable it stays, greyed out");

    nlohmann::json alone = {{"skills", {{"main", ""}, {"active", nlohmann::json::array()}, {"passive", nlohmann::json::array()}}}};
    talent = true;
    SkillsEditor empty(game.skills, game.traits);
    empty.setFocusInActive([&talent] { return talent; });
    empty.setBuild(&alone);
    empty.setSkillAt("active", 0, "Ice Focus", 20);
    const auto* said = empty.findChild<QLabel*>("lostSupports");
    check(said && !said->isHidden() && said->text().contains("Full DPS"), "a Focus Skill with nothing to feed it says so");
    empty.setSkillAt("active", 1, "Hammer of Ash", 20);
    check(alone["skills"]["active"][1].value("full_dps", false) && said->isHidden(), "a damage skill put beside it is ticked for Full DPS");

    nlohmann::json imported = {{{"name", "Ice Focus"}}, {{"name", "Biting Cold"}}, {{"name", "Hammer of Ash"}}};
    check(gamelog::feedFocusMain(imported, game.skills) == "Hammer of Ash" && imported[2].value("full_dps", false) && !imported[1].contains("full_dps") &&
              gamelog::feedFocusMain(imported, game.skills).empty(), "an import's Focus main skill gets the damage skill ticked, once");
}

void selftestSkills(const Selftest& self) {
    checkSupportTooltips(self);
    checkSlotLists(self);
    checkSupportRanking(self);
    checkGemLevels(self);
    checkSkillHoverCards(self);
    checkDragAndDrop(self);
    checkAnySupportSlot(self.game);
    checkSkillSwap(self.game);
    checkSkillSwapTicks(self.game);
    checkGreySkills(self);
    checkFocusInActive(self.game);
    checkSkillSwapTrait(self);
    checkImmolatingWorld(self);
    checkBarrierBurst(self);
    checkScentBottles(self);
    checkModuleAffixes(self);
    checkSharedCanvasSupports(self);
    checkPreciseCanvasSupports(self);
    checkPickerTagChange(self);
    checkSkillSlots(self);
}
