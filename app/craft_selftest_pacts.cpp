// The Crafter self-check, area "pacts" (craft_selftest.h).
// Pactspirits with their Fates, and the Follower tab.
#include "craft_selftest.h"

#include "Effects.h"
#include "FollowerEditor.h"
#include "GameLog.h"
#include "PactEditor.h"
#include "PactGives.h"
#include "Preferences.h"
#include "Theme.h"

#include "tob/Build.h"
#include "tob/Upgrades.h"

#include <QComboBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QSettings>
#include <QTabBar>
#include <QTemporaryDir>

#include <cmath>
#include <cstdio>
#include <functional>
#include <iostream>
#include <set>
#include <thread>

namespace {

// Follower skills' uptimes, and Pain Amplification's "taken by the target" as a debuff on the enemy (owner, 2026-12-05,
// issue #11).
void checkFollowerLines(const nlohmann::json& followers, const nlohmann::json& skills) {
    // A follower buff with a cooldown is up duration / cooldown of the time, used off cooldown (owner).
    const auto& warcry = skills["Tartarus: Fearless Warcry III"];
    check(std::abs(FollowerEditor::skillUptime(warcry, {}) - 0.75) < 1e-9 &&
              FollowerEditor::skillUptime(warcry, {"+50% additional Duration for this skill"}) == 1.0 &&
              std::abs(FollowerEditor::skillUptime(warcry, {"+1s Cooldown for this skill"}) - 0.6) < 1e-9 &&
              std::abs(FollowerEditor::skillUptime(warcry, {"+25% Cooldown Recovery Speed for this skill"}) - 0.9375) < 1e-9,
          "Fearless Warcry: 3s every 4s is up 75%, changed by its duration and cooldown mods");
    check(FollowerEditor::skillUptime(skills["Tartarus: Swift Shadow Raid III"], {}) == 1.0, "a buff without a cooldown is always up");
    // Black Hole III lasts 4 s every 6 s and buffs "for 4 s when this skill deals damage": renewed while it lasts, the buff
    // is up 4 + 4 s of every 6 s, all the time (owner, 2026-11-01).
    const auto& hole = skills["Tartarus: Black Hole III"];
    check(FollowerEditor::skillUptime(hole, {}) == 1.0 &&
              std::abs(FollowerEditor::skillUptime(hole, {"+3s Cooldown for this skill"}) - 8.0 / 9.0) < 1e-9,
          "Black Hole III's on-damage buff is up for the skill's 4 s plus the buff's 4 s");
    nlohmann::json witch = {{"follower", {{"letter", {{"title", "Witch Rat Follower"}, {"rarity", "Legendary"}, {"slots", 2}}},
                                          {"innate", {{"name", "Tartarus: Nether Grasp III"}, {"supports", {"Reaping Agony"}}}},
                                          {"skills", {{{"name", "Tartarus: Frost Terra III"}, {"supports", {"Pain Amplification"}}}}}}}};
    FollowerEditor::writeLines(witch, followers, skills);
    const auto& wl = witch["follower"]["player_lines"];
    check(std::find(wl.begin(), wl.end(),
                    "Clears 10 Affliction when this skill deals damage. Interval: 2s. +12% additional Damage Over Time "
                    "taken by the target for 8s") != wl.end(),
          "a follower's debuff on \"the target\" reaches the player");
    check(std::find(wl.begin(), wl.end(),
                    "Follower reaps 0.1s of Damage Over Time when dealing Damage Over Time. The effect has a 1s Recovery Time "
                    "against the same target") != wl.end(),
          "a follower's Reaping Agony is written as the follower's own reap");
    nlohmann::json fork = {{"follower", {{"letter", witch["follower"]["letter"]}, {"innate", {{"name", "Tartarus: Forking Thunder III"}}}}}};
    FollowerEditor::writeLines(fork, followers, skills);
    check(fork["follower"]["player_lines"] == nlohmann::json::array({"This skill inflicts Mark on Critical Strike"}), "a follower's Mark reaches the player");
    // So do its debuffs that name no enemy (owner, 2027-01-01), each from its own pool.
    const auto debuff = [&](const char* skill, const char* mod, bool tempered, const char* starts) {
        nlohmann::json entry = {{"name", skill}};
        if (tempered) entry["tempered"] = mod;
        else entry["supports"] = {mod};
        nlohmann::json b = {{"follower", {{"letter", witch["follower"]["letter"]}, {"innate", entry}}}};
        FollowerEditor::writeLines(b, followers, skills);
        const auto& written = b["follower"]["player_lines"];
        const bool up = std::ranges::any_of(written, [&](const nlohmann::json& l) { return l.is_string() && l.get<std::string>().starts_with(starts); });
        check(up, std::string("a follower's debuff reaches the enemy: ") + skill + " / " + mod + (up ? "" : " " + written.dump()));
    };
    debuff("Tartarus: Leap Attack III", "Chance Paralysis", true, "This skill inflicts Paralysis on hit");
    debuff("Tartarus: Thunder Spike III", "Weakened Elements", true, "-5% Elemental Resistance for the target");
    debuff("Origin Tartarus: Shackles of Malice III", "Amplification", false, "Deep Corrosion : -12% Erosion Resistance");
    debuff("Origin Tartarus: Safeguard Ring III", "Breakthrough", true, "Brand of Agony : Can inflict 1 additional Curse(s)");
    debuff("Origin Tartarus: Safeguard Ring III", "Breakthrough", true, "Followers can inflict 4 additional Curse(s)");
    // Debuffs on "the target" and what your buffs gain reach the player; an ailment asked for is not one inflicted.
    nlohmann::json mammoth = {{"follower", {{"letter", {{"title", "Witch Rat Follower"}, {"rarity", "Legendary"}, {"slots", 2}}},
                                            {"innate", {{"name", "Tartarus: Nether Grasp III"}}},
                                            {"skills", {{{"name", "Origin Tartarus: Berserking Blade III"}, {"supports", {"Armor Penetration", "Transmutation"}}},
                                                        {{"name", "Origin Tartarus: Spiral Strike III"}}}}}}};
    FollowerEditor::writeLines(mammoth, followers, skills);
    const auto& ml = mammoth["follower"]["player_lines"];
    const auto holds = [&](const char* part) {
        return std::ranges::any_of(ml, [&](const nlohmann::json& l) { return (l.is_string() ? l.get<std::string>() : l.value("text", "")).find(part) != std::string::npos; });
    };
    check(holds("+30% additional Physical Damage taken by the target") && holds("-15% Armor to the target for 4s when this skill hits an enemy with Trauma") &&
              holds("when a Steep Strike from this skill hits an enemy"),
          "Berserking Blade's Physical Damage taken and Armor cuts reach the player");
    check(std::ranges::find(mammoth["follower"]["ailments"], "Wilt") == mammoth["follower"]["ailments"].end(), "\"when inflicting Wilt\" is not an ailment the follower inflicts");
    // Elemental Infiltration: an Ignite on Split Firebolt, a Cold skill inflicting Cold Infiltration and a Lightning skill make all three Resonances.
    const auto resonance = [&](const std::vector<std::string>& innate, const std::vector<std::string>& bolt) {
        std::string cold, coldMod;   // a Cold skill whose drop pool can inflict Cold Infiltration
        for (const auto& [skill, pools] : followers["mods"].items())
            if (cold.empty() && skill.starts_with("Tartarus: ") && skill.ends_with(" III"))
                for (const auto& m : pools["drop"])
                    for (const auto& l : m["lines"])
                        if (l.get<std::string>().find("nflicts Cold Infiltration") != std::string::npos) cold = skill, coldMod = m.value("name", "");
        nlohmann::json lioness = {{"follower", {{"letter", {{"title", "Leonora Golden-Mane Bastion"}, {"rarity", "ULT"}, {"slots", 2}}},
                                                {"innate", {{"name", innate.at(0)}}},
                                                {"skills", {{{"name", "Origin Tartarus: Split Firebolt III"}, {"supports", bolt}}, {{"name", cold}, {"supports", {coldMod}}}}}}}};
        FollowerEditor::writeLines(lioness, followers, skills);
        return std::ranges::any_of(lioness["follower"]["player_lines"], [](const nlohmann::json& l) {
            return (l.is_string() ? l.get<std::string>() : l.value("text", "")).find("inflicts Elemental Infiltration") != std::string::npos;
        });
    };
    check(resonance({"Tartarus: Lightning Storm III"}, {"Additional Ignite"}), "Elemental Infiltration counts when the follower has all three Resonances");
    check(!resonance({"Tartarus: Lightning Storm III"}, {}) && !resonance({"Tartarus: Ice Lances III"}, {"Additional Ignite"}),
          "Elemental Infiltration stays off without an Ignite or a Lightning skill");
    // Synergy Shift: the follower's elements, by its skills' uses (Black Hole itself is Physical).
    const auto shift = [&](const char* innate, const char* other) {
        nlohmann::json rat = {{"follower", {{"letter", {{"title", "Witch Rat Follower"}, {"rarity", "Legendary"}, {"slots", 2}}},
                                            {"innate", {{"name", innate}}},
                                            {"skills", {{{"name", "Origin Tartarus: Black Hole III"}}, {{"name", other}}}}}}};
        FollowerEditor::writeLines(rat, followers, skills);
        for (const auto& l : rat["follower"]["player_lines"])
            if (l.is_string() && l.get<std::string>().starts_with("Synergy Shift from")) return l.get<std::string>();
        return std::string();
    };
    check(shift("Tartarus: Frost Terra III", "Tartarus: Ice Lances III") == "Synergy Shift from the follower's damage: 100% Cold",
          "Synergy Shift lowers the one element the follower deals");
    const std::string both = shift("Tartarus: Lightning Storm III", "Tartarus: Ice Lances III");
    check(both.find("% Cold, ") != std::string::npos && both.ends_with("% Lightning"), "Synergy Shift's stacks are shared by two elements");
    nlohmann::json roar = {{"follower", {{"letter", {{"title", "Witch Rat Follower"}, {"rarity", "Legendary"}, {"slots", 2}}},
                                         {"innate", {{"name", "Tartarus: Nether Grasp III"}}},
                                         {"skills", {{{"name", "Origin Tartarus: Raging Warcry III"}}}}}}};
    FollowerEditor::writeLines(roar, followers, skills);
    check(std::ranges::any_of(roar["follower"]["player_lines"], [](const nlohmann::json& l) { return l.is_string() && l.get<std::string>().ends_with("hit by an attack every 4 s"); }),
          "Raging Warcry's debuff carries the time between its casts");
    // Breakthrough: Adaptive Armor's lines are always up; Frost Shield's own are up 4 s of 6 s.
    nlohmann::json lion = {{"follower", {{"letter", {{"title", "Leonora Golden-Mane Bastion"}, {"rarity", "ULT"}, {"slots", 2}}},
                                         {"innate", {{"name", "Tartarus: Ice Lances III"}}},
                                         {"skills", {{{"name", "Origin Tartarus: Frost Shield III"}, {"tempered", "Breakthrough"}}}}}}};
    FollowerEditor::writeLines(lion, followers, skills);
    const auto& ll = lion["follower"]["player_lines"];
    check(std::count_if(ll.begin(), ll.end(), [](const nlohmann::json& l) { return l.is_string() && l.get<std::string>().starts_with("For each "); }) == 4,
          "Adaptive Armor's four lines reach the player, always up");
    const auto shared = [](const nlohmann::json& list, const std::string& text) {
        return std::ranges::find_if(list, [&](const nlohmann::json& l) { return (l.is_string() ? l.get<std::string>() : l.value("text", "")) == text; });
    };
    const auto shieldMax = shared(ll, "-10% Max Elemental and Erosion Resistance");
    check(shieldMax != ll.end() && shieldMax->is_object() && std::abs(shieldMax->value("uptime", 0.0) - 4.0 / 6.0) < 1e-9 &&
              shared(ll, "Lasts 4s") == ll.end(),
          "Frost Shield's effect on allies reaches the player, 4 s of 6 s");
    // Emergency Evasion: a stack of Deflection each time the follower uses its skill, always up.
    nlohmann::json frigid = {{"follower", {{"letter", {{"title", "Selene Blade of the Silver Moon"}, {"rarity", "ULT"}, {"slots", 2}}},
                                           {"innate", {{"name", "Tartarus: Frigid Transmission III"}, {"supports", {"Emergency Evasion"}}}}}}};
    FollowerEditor::writeLines(frigid, followers, skills);
    const auto& fl = frigid["follower"]["player_lines"];
    check(std::ranges::any_of(fl, [](const nlohmann::json& l) { return l.is_string() && l.get<std::string>().starts_with("Gains 1 stack(s) of Deflection every "); }),
          "Emergency Evasion gives the player Deflection at the follower's own pace");
    // Focused Slash (owner, 2026-12-26): Fortify is yours, at the pace of its Steep Strikes: 30% + Transmutation's 70% of a use every 3 s.
    nlohmann::json focused = {{"follower", {{"letter", {{"title", "Selene Blade of the Silver Moon"}, {"rarity", "ULT"}, {"slots", 2}}},
                                            {"innate", {{"name", "Origin Tartarus: Focused Slash III"}, {"supports", {"Amplification", "Transmutation"}}}}}}};
    FollowerEditor::writeLines(focused, followers, skills);
    const auto& fortify = focused["follower"]["player_lines"];
    check(shared(fortify, "Gains 8 stack(s) of Fortify every 3 s") != fortify.end() && shared(fortify, "Gains 2 stack(s) of Fortify every 3 s") != fortify.end() &&
              shared(fortify, "Loses 3 stack(s) of Fortify every 3 s") != fortify.end() &&   // with each skill the follower casts
              shared(fortify, "United Front : Fortify gains an additional effect: +2% Attack and Cast Speed") != fortify.end() &&
              shared(fortify, "Fortify affects Followers as well") == fortify.end(),
          "Focused Slash's Fortify and United Front reach the player");
    // Bubo Plague (owner, 2026-12-26): its Wilt stacks from its hit rate: Ice Lances at 3 casts a second for 1.5 s x 0.7.
    nlohmann::json plague = {{"follower", {{"letter", {{"title", "Bubo Plague"}, {"rarity", "ULT"}, {"slots", 2}}},
                                           {"innate", {{"name", "Tartarus: Ice Lances III"}, {"supports", {"Improved Corrosion"}}}}}}};
    FollowerEditor::writeLines(plague, followers, skills);
    check(std::abs(plague["follower"].value("wilt_stacks", 0.0) - 3.0 * 1.5 * 0.7) < 1e-9 &&
              shared(plague["follower"]["player_lines"], "Inflicted Wilt gains an additional effect: +1% additional Non-Erosion Damage taken (multiplies)") !=
                  plague["follower"]["player_lines"].end(),
          "Bubo Plague's Wilt stacks come from the follower's hit rate");
    nlohmann::json tonic = {{"follower", {{"letter", {{"title", "Selene Blade of the Silver Moon"}, {"rarity", "ULT"}, {"slots", 2}}},
                                          {"innate", {{"name", "Tartarus: Life Tonic III"}}}}}};
    FollowerEditor::writeLines(tonic, followers, skills);
    const auto& tl = tonic["follower"]["player_lines"];
    const auto heals = shared(tl, "Restores 3% Max Life per second while the skill lasts"),
               atOnce = shared(tl, "Restores 30% Max Life when casting this skill if you are at Low Life. Interval: 10 s");
    check(heals != tl.end() && heals->is_object() && std::abs(heals->value("uptime", 0.0) - 4.0 / 6.0) < 1e-9 && atOnce != tl.end() && atOnce->is_string(),
          "Life Tonic heals the player: its regeneration for 4 s of 6 s, its Low Life heal in full");
    // GRosa2_Mana's Selene (owner, 2026-12-05): Tactical Synergy on both Charging Warcry (3 s of 4 s) and Shadow Dash
    // (3 s cooldown) is one buff, always up; Shadow Dash's debuff stacks refresh on each cast, so its 5 stacks hold.
    nlohmann::json selene = {
        {"follower",
         {{"letter", {{"title", "Selene Blade of the Silver Moon"}, {"rarity", "ULT"}, {"slots", 2}}},
          {"innate", {{"name", "Tartarus: Charging Warcry III"}, {"supports", {"Evasive Maneuver", "Tactical Synergy"}}}},
          {"skills", {{{"name", "Origin Tartarus: Shadow Dash III"}, {"supports", {"Tactical Synergy", "Amplification"}}},
                      {{"name", "Tartarus: Shockwave Warcry II"}, {"supports", {"Extended Duration"}}}}}}}};
    FollowerEditor::writeLines(selene, followers, skills);
    const auto& sl = selene["follower"]["player_lines"];
    const auto count = [&](const std::string& text) {
        return std::count_if(sl.begin(), sl.end(), [&](const nlohmann::json& l) { return (l.is_string() ? l.get<std::string>() : l.value("text", "")) == text; });
    };
    const std::string synergy = "+30% Damage for this unit and nearby allies for 3s when this skill is used";
    check(count(synergy) == 1 && std::find(sl.begin(), sl.end(), synergy) != sl.end(),
          "a buff from two follower skills is written once, at the larger uptime (Tactical Synergy, always up)");
    check(std::find(sl.begin(), sl.end(), "Enemies take +50% additional damage") != sl.end(),
          "Shadow Dash III's debuff holds its 5 stacks: cast every 3 s, they last 4 s");
    const bool attackSpeed = std::any_of(sl.begin(), sl.end(), [](const nlohmann::json& l) {
        return l.is_object() && l.value("text", "") == "+32% Attack Speed for allies" && l.value("skill", "") == "Tartarus: Charging Warcry III";
    });
    check(attackSpeed, "Charging Warcry's Attack Speed stays timed, 3 s of every 4 s");
}

// The Pactspirit page's hover DPS (owner, 2026-11-22: as the Talent page's), on Youga Ultimate One with Witch of the
// Night at level 4 and a Critical Strike Damage Micro Fate in her first node: each pick's lines worked out here.
nlohmann::json pactHoverBuild(const nlohmann::json& youga) {
    nlohmann::json b = youga;
    nlohmann::json& witch = b["pactspirits"][1];
    witch["level"] = 4;
    witch["fates"]["0"] = {{"name", "Micro Fate: Critical Strike Damage"}, {"values", {13, 13}}};
    return b;
}

void checkPactDpsLines(const tob::GameData& game, const CraftData& data, const nlohmann::json& youga) {
    nlohmann::json b = pactHoverBuild(youga);
    PactEditor page(data.pactspirits, data.fates);
    page.setDpsFunction([&game](const nlohmann::json& build) { return tob::buildDps(game, build); });
    page.setBuild(&b);
    using Part = PactEditor::Part;
    const QString portrait = page.placeDpsText({1, Part::Portrait, 0}), node = page.placeDpsText({1, Part::Node, 0}),
                  later = page.placeDpsText({1, Part::Node, 5}), major = page.placeDpsText({1, Part::Major, 0}),
                  noUndetermined = page.placeDpsText({1, Part::Undetermined, 0});
    page.select({1, Part::Portrait, 0});
    const QString level = page.levelDpsText(6), sameLevel = page.levelDpsText(4), pact = page.pactDpsText("Dreamweaver"),
                  samePact = page.pactDpsText("Witch of the Night");
    page.select({1, Part::Node, 0});
    const QString sameFate = page.fateDpsText("Micro Fate: Critical Strike Damage"), restore = page.fateDpsText(""),
                  fate = page.fateDpsText("Micro Fate: Block Ratio");
    page.select({1, Part::Undetermined, 0});
    // An Undetermined Fate chosen by a click on its tile: removing it gives the +6% back; its empty extra slot takes a Fate.
    auto* kinds = page.findChild<QListWidget*>("undetermined");
    for (int i = 0; kinds && i < kinds->count(); ++i)
        if (kinds->item(i)->data(Qt::UserRole) == "1 Micro") {
            emit kinds->itemClicked(kinds->item(i));
            break;
        }
    const QString removeUndetermined = page.placeDpsText({1, Part::Undetermined, 0}),
                  emptyExtra = page.placeDpsText({1, Part::Extra, 0});
    page.select({1, Part::Extra, 0});
    const QString extraFate = page.fateDpsText("Micro Fate: Critical Strike Damage");
    std::printf("    pact hovers: portrait %s | node %s | major %s | level 6 %s | Dreamweaver %s | restore %s | Block Ratio %s"
                " | remove 1 Micro %s | extra slot %s\n",
                qPrintable(portrait), qPrintable(QString(node).replace('\n', " / ")), qPrintable(major), qPrintable(level),
                qPrintable(pact), qPrintable(restore), qPrintable(fate), qPrintable(removeUndetermined),
                qPrintable(extraFate));
    const QStringList nodeLines = node.split('\n');
    check(portrait.startsWith("Removing this Pactspirit: -") && nodeLines.size() == 2 &&
              nodeLines[0].startsWith("Deactivating this node alone: -") && !portrait.endsWith(nodeLines[0].section(':', 1)) &&
              nodeLines[1].startsWith("Restoring the original node: ") && nodeLines[1] == restore &&
              later.startsWith("Deactivating this node alone: ") && !later.contains('\n') &&
              major.startsWith("Deactivating this node alone: ") && noUndetermined.startsWith("Deactivating this node alone: -") &&
              !noUndetermined.contains(QChar(0x0a)),
          "Pactspirit hovers: removing a Pactspirit, deactivating a node, the major node or the empty Undetermined slot, "
          "restoring a node's own effect");
    check(level.startsWith("Setting it to level 6: ") && sameLevel.isEmpty() && pact.startsWith("Putting it on this portrait: ") &&
              samePact.isEmpty() && sameFate.isEmpty() && fate.startsWith("Putting it in this slot: ") &&
              removeUndetermined.startsWith("Removing the Undetermined Fate: +") && emptyExtra.isEmpty() &&
              extraFate.startsWith("Putting it in this slot: +"),
          "Pactspirit hovers: a level, a Pactspirit and a Fate offered show their DPS change; what "
          "is already there shows none");
}

// The cards show at once with a slow DPS function, and their DPS lines come from the background: the board, a level
// button and a Pactspirit inventory tile.
void checkPactHoverCards(const tob::GameData& game, const CraftData& data, const nlohmann::json& youga) {
    nlohmann::json b = pactHoverBuild(youga);
    PactEditor page(data.pactspirits, data.fates);
    page.setDpsFunction([&game](const nlohmann::json& build) {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        return tob::buildDps(game, build);
    });
    page.setBuild(&b);
    page.resize(1600, 900);
    page.show();
    for (int k = 0; k < 3; ++k) QApplication::processEvents();
    using Part = PactEditor::Part;
    QElapsedTimer clock;
    clock.start();
    const bool notYet = !page.askPlaceDps({1, Part::Node, 0}).has_value();
    const qint64 askMs = clock.elapsed();
    std::optional<QString> came;
    while (!(came = page.askPlaceDps({1, Part::Node, 0})) && clock.elapsed() < 30000)
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    check(notYet && askMs < 250 && came && *came == page.placeDpsText({1, Part::Node, 0}),
          "a Pactspirit hover's DPS is worked out in the background, then kept for the build");
    QWidget* card = nullptr;
    auto cardDps = [&card] { return card ? card->property("dps").toString() : QString(); };
    // Hovers a widget as a real pointer would and waits for the card's DPS lines.
    auto hover = [&](QWidget* w, const std::function<void()>& send, const char* expect) {
        w->setAttribute(Qt::WA_UnderMouse);
        QElapsedTimer t;
        t.start();
        send();
        const qint64 shownMs = t.elapsed();
        for (QWidget* top : QApplication::topLevelWidgets())
            if (top->objectName() == "pactCard") card = top;
        const QString atOnce = cardDps(), title = card ? card->property("title").toString() : QString();
        while (!cardDps().contains(expect) && t.elapsed() < 30000) QApplication::processEvents(QEventLoop::AllEvents, 20);
        std::printf("    pact card %s: shown in %lld ms, DPS after %lld ms: %s\n", qPrintable(title),
                    static_cast<long long>(shownMs), static_cast<long long>(t.elapsed()), qPrintable(cardDps()));
        w->setAttribute(Qt::WA_UnderMouse, false);
        return card && card->isVisible() && shownMs < 250 && !title.isEmpty() && atOnce.isEmpty() && cardDps().contains(expect);
    };
    QWidget* board = page.findChild<QWidget*>("pactBoard");
    const QPoint at = page.boardPoint({1, Part::Major, 0});
    const bool boardOk = board && hover(board, [&] {
        QMouseEvent move(QEvent::MouseMove, at, board->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(board, &move);
    }, "Deactivating this node alone: ");
    page.select({1, Part::Portrait, 0});
    QApplication::processEvents();
    QWidget* six = page.findChild<QPushButton*>("level6");
    const bool levelOk = six && hover(six, [&] {
        QEvent enter(QEvent::Enter);
        QApplication::sendEvent(six, &enter);
    }, "Setting it to level 6: ");
    auto* list = page.findChild<QListWidget*>("pactInventory");
    QListWidgetItem* dream = nullptr;
    for (int i = 0; list && i < list->count(); ++i)
        if (list->item(i)->data(Qt::UserRole).toString() == "Dreamweaver") dream = list->item(i);
    if (dream) list->scrollToItem(dream);
    QApplication::processEvents();
    const QPoint tile = dream ? list->visualItemRect(dream).center() : QPoint();
    const bool tileOk = dream && hover(list->viewport(), [&] {
        QMouseEvent move(QEvent::MouseMove, tile, list->viewport()->mapToGlobal(tile), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(list->viewport(), &move);
    }, "Putting it on this portrait: ");
    check(boardOk && levelOk && tileOk,
          "Pactspirit hover cards (board, level, inventory) show at once; their DPS lines come once worked out");
    if (card) card->hide();
    page.hide();
}

// The inventories' DPS changes beside the names (a player's request, 2026-12-30): the hovers' own numbers, best first, with
// those that change nothing in the inventory's order; another slot or another build brings its own.
void checkPactListDps(const tob::GameData& game, const CraftData& data, const nlohmann::json& youga) {
    using Part = PactEditor::Part;
    constexpr int kChange = Qt::UserRole + 10;   // PactEditor.cpp, TileRole
    nlohmann::json b = pactHoverBuild(youga);
    PactEditor page(data.pactspirits, data.fates);
    page.setBuild(&b);
    page.resize(1500, 900);
    auto* fates = page.findChild<QListWidget*>("fateInventory");
    auto* pacts = page.findChild<QListWidget*>("pactInventory");
    auto names = [](const QListWidget* list) {
        QStringList out;
        for (int i = 0; i < list->count(); ++i) out << list->item(i)->data(Qt::UserRole).toString();
        return out;
    };
    auto texts = [](const QListWidget* list) {
        QStringList out;
        for (int i = 0; i < list->count(); ++i) out << list->item(i)->data(kChange).toString();
        return out;
    };
    // No DPS function, then one that gives none: the list as it always was.
    page.select({1, Part::Node, 0});
    page.show();
    page.waitForRanks();
    const QStringList plain = names(fates);
    const int plainHeight = fates->gridSize().height();
    page.setDpsFunction([](const nlohmann::json&) { return 0.0; });
    page.waitForRanks();
    check(names(fates) == plain && texts(fates).join("").isEmpty() && fates->gridSize().height() == plainHeight,
          "with no DPS to compare the Fate inventory stays as it was");
    page.setDpsFunction([&game](const nlohmann::json& build) { return tob::buildDps(game, build); });
    // Each place: its list's order and numbers against the hovers', worked out one by one.
    auto good = [&](const PactEditor::Pick& pick, QListWidget* list, const QStringList& before, const char* what) {
        page.select(pick);
        QElapsedTimer clock;
        clock.start();
        page.waitForRanks();
        const qint64 ms = clock.elapsed();
        const QStringList now = names(list), change = texts(list);
        int same = 0, gains = 0, none = 0, losses = 0, blank = 0;
        bool order = true;
        double last = 1e300;
        QString lastName;
        for (int i = 0; i < now.size(); ++i) {
            const QString hover = list == pacts ? page.pactDpsText(now[i]) : page.fateDpsText(now[i]);
            const bool zero = change[i] == QString::fromUtf8("±0%");
            same += change[i].isEmpty() ? hover.isEmpty()
                    : zero              ? hover.contains("+0.00%") || hover.contains("-0.00%")
                                        : hover.contains(" " + change[i] + " DPS");
            const double value = QString(change[i]).remove('%').remove(QString::fromUtf8("±")).toDouble();   // the one there: 0
            order = order && (value < last || (value == last && (value != 0.0 || before.indexOf(lastName) < before.indexOf(now[i]))));
            last = value;
            lastName = now[i];
            blank += change[i].isEmpty();
            ++(value > 0 ? gains : value < 0 ? losses : none);
        }
        std::printf("    pact list %s: %d entries in %lld ms, best %s %s | %d gain, %d none, %d lose\n", what, int(now.size()),
                    static_cast<long long>(ms), qPrintable(now.value(0)), qPrintable(change.value(0)), gains, none, losses);
        check(same == now.size() && QSet<QString>(now.begin(), now.end()) == QSet<QString>(before.begin(), before.end()) && blank <= 1,
              std::string("the inventory's DPS changes are the hovers' (") + what + ")");
        check(order && gains + none > 0, std::string("the inventory lists the best DPS first, no change in its own order (") + what + ")");
        return change;
    };
    const QStringList first = good({1, Part::Node, 0}, fates, plain, "Micro slot with a Fate");
    const QStringList firstOrder = names(fates);
    check(texts(fates)[firstOrder.indexOf("Micro Fate: Critical Strike Damage")].isEmpty() && fates->selectedItems().size() == 1 &&
              fates->selectedItems()[0]->data(Qt::UserRole).toString() == "Micro Fate: Critical Strike Damage",
          "the Fate in the slot has no number and stays marked");
    // The search and the hidden tiles hold through a sort.
    page.findChild<QLineEdit*>("fateSearch")->setText("critical");
    QStringList seen;
    for (int i = 0; i < fates->count(); ++i)
        if (!fates->item(i)->isHidden()) seen << fates->item(i)->data(Qt::UserRole).toString();
    good({1, Part::Node, 2}, fates, plain, "empty Micro slot");
    QStringList after;
    for (int i = 0; i < fates->count(); ++i)
        if (!fates->item(i)->isHidden()) after << fates->item(i)->data(Qt::UserRole).toString();
    seen.sort();
    after.sort();
    check(!seen.isEmpty() && seen == after && seen.size() < plain.size(), "the search holds as the inventory is sorted again");
    page.findChild<QLineEdit*>("fateSearch")->clear();
    check(texts(fates) != first, "another slot brings its own numbers");
    // Back on the first slot its numbers show at once.
    page.select({1, Part::Node, 0});
    check(!page.ranksPending() && texts(fates) == first && names(fates) == firstOrder, "a slot seen before shows its numbers at once");
    // Medium Fates' own order: before there is a DPS to sort them by.
    PactEditor other(data.pactspirits, data.fates);
    nlohmann::json copy = b;
    other.setBuild(&copy);
    other.select({1, Part::Node, 6});
    good({1, Part::Node, 6}, fates, names(other.findChild<QListWidget*>("fateInventory")), "Medium slot");
    const QStringList pactsBefore = names(other.findChild<QListWidget*>("pactInventory"));
    good({1, Part::Portrait, 0}, pacts, pactsBefore, "Pactspirits");
    // The best one clicked goes in the slot; the numbers follow the build, from this tab or another.
    page.select({1, Part::Node, 0});
    page.waitForRanks();
    const QString best = names(fates)[0];
    emit fates->itemClicked(fates->item(0));
    check(b["pactspirits"][1]["fates"]["0"]["name"] == best.toStdString() && page.ranksPending(),
          "a click on the best Fate puts it in the slot, and the numbers are worked out again");
    good({1, Part::Node, 0}, fates, plain, "after the click");
    const QStringList then = texts(fates);
    b["pactspirits"][2] = {{"name", ""}, {"kind", "custom"}, {"lines", nlohmann::json::array()}};
    page.buildChanged();
    const bool asked = page.ranksPending();
    good({1, Part::Node, 0}, fates, plain, "after another tab's edit");
    check(asked && texts(fates) != then, "an edit elsewhere brings the numbers of the new build");
    page.hide();
    check(!page.ranksPending(), "with the tab closed nothing is worked out");
    if (const char* files = env("TOB_PACT_LIST_TIME"))   // optional: other builds' times, their paths with ; between
        for (const QString& file : QString(files).split(';')) {
            nlohmann::json slow = readJson(std::filesystem::path(file.toStdWString()));
            PactEditor tab(data.pactspirits, data.fates);
            tab.setDpsFunction([&game](const nlohmann::json& build) { return tob::buildDps(game, build); });
            tab.setBuild(&slow);
            tab.show();
            for (const auto& pick : {PactEditor::Pick{0, Part::Portrait, 0}, {0, Part::Node, 0}, {0, Part::Node, 6}}) {
                QElapsedTimer clock;
                clock.start();
                tab.select(pick);
                const double held = clock.nsecsElapsed() / 1e6;
                tab.waitForRanks();
                const double full = clock.nsecsElapsed() / 1e6;
                std::printf("    pact list time %s, %s: window held %.1f ms, filled in %.0f ms\n", qPrintable(file.section('/', -1)),
                            pick.part == Part::Portrait ? "Pactspirits" : pick.index < 6 ? "Micro" : "Medium", held, full);
            }
        }
    if (const char* shot = env("TOB_PACT_LIST_SHOT")) {   // optional: the tab at a normal and a narrow width
        theme::apply("game", theme::Shape::Soft);
        page.show();
        for (const int width : {1500, 1000})
            for (const auto& [pick, name] : {std::pair{PactEditor::Pick{1, Part::Node, 2}, "micro"}, {{1, Part::Node, 6}, "medium"}, {{1, Part::Portrait, 0}, "pacts"}}) {
                page.resize(width, width == 1500 ? 900 : 700);
                page.select(pick);
                page.waitForRanks();
                for (int k = 0; k < 3; ++k) QApplication::processEvents();
                page.grab().save(QString("%1_%2_%3.png").arg(shot, name).arg(width));
            }
        page.hide();
    }
}

// A chain node's hover shows what that node alone gives (owner, 2026-12-02), never the nodes after or before it: with
// the chain cut right after a node, deactivating it alone is what cutting the chain one step earlier does, and
// activating the next one alone is what lengthening the chain by one does.
void checkPactNodeAlone(const tob::GameData& game, const CraftData& data, const nlohmann::json& youga) {
    using Part = PactEditor::Part;
    nlohmann::json b = pactHoverBuild(youga);
    PactEditor page(data.pactspirits, data.fates);
    page.setDpsFunction([&game](const nlohmann::json& build) { return tob::buildDps(game, build); });
    page.setBuild(&b);
    auto chainOf = [&](int active) {
        nlohmann::json v = b;
        v["pactspirits"][1]["active"] = active;
        PactEditor::writeLines(v, data.pactspirits, data.fates);
        return tob::buildDps(game, v);
    };
    // The chain's order is nodes 0, 1, 6, 2, 3, 7, 4, 5, 8: right-clicking node 4 (step 6) leaves 6 steps, node 7 last.
    page.toggleActive({1, Part::Node, 4});
    const double now = tob::buildDps(game, b), shorter = chainOf(5), longer = chainOf(7);
    const QString last = page.placeDpsText({1, Part::Node, 7}), next = page.placeDpsText({1, Part::Node, 4}),
                  beyond = page.placeDpsText({1, Part::Node, 5});
    std::printf("    pact node alone: last active %s | next %s | further %s (chain one shorter %s, one longer %s, active %d)\n",
                qPrintable(last), qPrintable(next), qPrintable(beyond), qPrintable(dpsPercent(shorter / now - 1.0)),
                qPrintable(dpsPercent(longer / now - 1.0)), b["pactspirits"][1].value("active", 0));
    check(b["pactspirits"][1].value("active", 0) == 6 && last == "Deactivating this node alone: " + dpsPercent(shorter / now - 1.0) + " DPS" &&
              next == "Activating this node alone: " + dpsPercent(longer / now - 1.0) + " DPS" &&
              beyond.startsWith("Activating this node alone: ") && !b["pactspirits"][1].contains("alone_step"),
          "a Pactspirit node's hover shows what that node alone gives, on or off");
    page.waitForDps();
}

// Changing the Pactspirit on a portrait keeps the slot's Fates (owner, 2026-11-22): its branch nodes' Fates and its
// Undetermined Fate with the Fates in its slots; the new one starts at level 6 with its chain whole.
void checkPactKeepsFates(const CraftData& data, const nlohmann::json& youga) {
    nlohmann::json b = pactHoverBuild(youga);
    nlohmann::json& witch = b["pactspirits"][1];
    witch["active"] = 5;
    witch["undetermined"] = {{"variant", "1 Micro"},
                             {"slots", {{{"name", "Micro Fate: Critical Strike Damage"}, {"values", {13, 13}}}}}};
    const nlohmann::json fates = witch["fates"], undetermined = witch["undetermined"];
    PactEditor page(data.pactspirits, data.fates);
    page.setBuild(&b);
    page.select({1, PactEditor::Part::Portrait, 0});
    auto* list = page.findChild<QListWidget*>("pactInventory");
    QListWidgetItem* other = nullptr;
    std::set<QString> worn;
    for (const auto& p : b["pactspirits"]) worn.insert(QString::fromStdString(p.value("name", "")));
    for (int i = 0; list && i < list->count() && !other; ++i)
        if (!worn.count(list->item(i)->data(Qt::UserRole).toString())) other = list->item(i);
    if (other) emit list->itemClicked(other);
    const nlohmann::json& now = b["pactspirits"][1];
    bool fateLine = false;
    for (const auto& l : now.value("lines", nlohmann::json::array()))
        fateLine = fateLine || l.get<std::string>().find("Critical Strike Damage") != std::string::npos;
    std::printf("    Pactspirit changed to %s: %s\n", other ? qPrintable(other->data(Qt::UserRole).toString()) : "(none)",
                now.dump().substr(0, 240).c_str());
    check(other && now.value("name", "") == other->data(Qt::UserRole).toString().toStdString() && now["fates"] == fates &&
              now["undetermined"] == undetermined && now.value("level", 0) == 6 && !now.contains("active") && fateLine,
          "changing a portrait's Pactspirit keeps its Fates and Undetermined Fate (level 6, chain whole)");
}

// Settings > Default Pactspirit level (owner, 2026-12-31): a Pactspirit newly put on a portrait starts there, its hover
// and the list work it out there; those already in the build keep their level.
void checkPactDefaultLevel(const tob::GameData& game, const CraftData& data, const nlohmann::json& youga) {
    using Part = PactEditor::Part;
    // The self-check has no settings store (no organization name): one of its own for this check.
    const QTemporaryDir store;
    const QSettings::Format format = QSettings::defaultFormat();
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, store.path());
    QCoreApplication::setOrganizationName("TorchOfBuildingSelfCheck");
    nlohmann::json b = pactHoverBuild(youga);
    b["pactspirits"][1]["level"] = 5;
    PactEditor page(data.pactspirits, data.fates);
    page.setBuild(&b);
    page.setDpsFunction([&game](const nlohmann::json& build) { return tob::buildDps(game, build); });
    page.select({1, Part::Portrait, 0});
    auto* list = page.findChild<QListWidget*>("pactInventory");
    page.show();
    page.waitForRanks();
    auto changes = [&] {
        std::map<QString, QString> out;
        for (int i = 0; i < list->count(); ++i) out[list->item(i)->data(Qt::UserRole).toString()] = list->item(i)->data(Qt::UserRole + 10).toString();
        return out;
    };
    const std::map<QString, QString> atSix = changes();
    const nlohmann::json before = b;
    prefs::setPactLevel(2);
    page.buildChanged();
    page.waitForRanks();
    const std::map<QString, QString> atTwo = changes();
    check(b == before, "a new default level leaves the Pactspirits in the build as they are");
    QListWidgetItem* other = nullptr;   // one whose level changes the DPS, so the numbers can tell
    for (int i = 0; i < list->count() && !other; ++i) {
        const QString name = list->item(i)->data(Qt::UserRole).toString();
        if (!atTwo.at(name).isEmpty() && atTwo.at(name) != atSix.at(name)) other = list->item(i);
    }
    check(other, "the list's DPS follows the default level");
    if (other) {
        const QString name = other->data(Qt::UserRole).toString();
        check(page.pactDpsText(name).contains(" " + atTwo.at(name) + " DPS"), "and so does the hover's");
        emit list->itemClicked(other);
        const nlohmann::json& now = b["pactspirits"][1];
        check(now.value("name", "") == name.toStdString() && now.value("level", 0) == 2, "a new Pactspirit starts at the default level");
    }
    prefs::setPactLevel(9);
    const bool most = prefs::pactLevel() == 6;
    QCoreApplication::setOrganizationName({});
    QSettings::setDefaultFormat(format);
    check(most, "the default level is 6 at most");
}

// Settings > Default roll (owner, 2026-12-24): a Fate newly put in a slot starts there; one already there keeps its rolls,
// and one saved with none stays at its top.
void checkFateDefaultRoll(const CraftData& data, const nlohmann::json& youga) {
    nlohmann::json b = pactHoverBuild(youga);
    nlohmann::json& witch = b["pactspirits"][1];
    witch["undetermined"] = {{"variant", "1 Micro"}, {"slots", {{{"name", "Micro Fate: Fire Resistance"}, {"values", nlohmann::json::array()}}}}};
    defaultroll::setPercent(50);
    PactEditor page(data.pactspirits, data.fates);
    page.setBuild(&b);
    page.select({1, PactEditor::Part::Extra, 0});
    auto has = [&](const char* text) {
        PactEditor::writeLines(b, data.pactspirits, data.fates);
        for (const auto& l : b["pactspirits"][1].value("lines", nlohmann::json::array()))
            if (l.get<std::string>() == text) return true;
        return false;
    };
    const bool top = has("+7% Fire Resistance");
    auto* fates = page.findChild<QListWidget*>("fateInventory");
    for (int i = 0; fates && i < fates->count(); ++i)
        if (fates->item(i)->data(Qt::UserRole).toString() == "Micro Fate: Cold Resistance") emit fates->itemClicked(fates->item(i));
    const bool half = has("+6% Cold Resistance");
    defaultroll::setPercent(100);
    check(top && half && has("+6% Cold Resistance"), "a new Fate starts at the default roll and keeps it; a saved one stays as it was");
}

// The Undetermined Fate's nodes switch off and on by themselves while the major node stays on (owner, 2026-12-02): a
// right-click on an extra Fate slot drops only that slot's lines, its hover says what that changes, and the empty
// slot's own +6% damage switches the same way.
void checkPactUndeterminedSwitch(const tob::GameData& game, const CraftData& data, const nlohmann::json& youga) {
    using Part = PactEditor::Part;
    nlohmann::json b = pactHoverBuild(youga);
    b["pactspirits"][1]["undetermined"] = {{"variant", "2 Micro"},
                                           {"slots", {{{"name", "Micro Fate: Critical Strike Damage"}, {"values", {13, 13}}},
                                                      {{"name", "Micro Fate: Critical Strike Damage"}, {"values", {13, 13}}}}}};
    PactEditor::writeLines(b, data.pactspirits, data.fates);
    PactEditor page(data.pactspirits, data.fates);
    page.setDpsFunction([&game](const nlohmann::json& build) { return tob::buildDps(game, build); });
    page.setBuild(&b);
    const nlohmann::json& witch = b["pactspirits"][1];
    auto critLines = [&witch] {
        int n = 0;
        for (const auto& l : witch.value("lines", nlohmann::json::array()))
            n += l.get<std::string>().find("Critical Strike Damage") != std::string::npos;
        return n;
    };
    const nlohmann::json linesOn = witch["lines"];
    const int on = critLines();
    const double dpsOn = tob::buildDps(game, b);
    const QString hoverOn = page.placeDpsText({1, Part::Extra, 0});
    page.toggleActive({1, Part::Extra, 0});
    const int oneOff = critLines();
    const double dpsOff = tob::buildDps(game, b);
    const QString hoverOff = page.placeDpsText({1, Part::Extra, 0});
    std::printf("    Undetermined extra slot: on %s | off %s\n", qPrintable(hoverOn), qPrintable(hoverOff));
    check(witch.value("undetermined_off", nlohmann::json()) == nlohmann::json::array({0}) && !witch.contains("active") &&
              oneOff > 0 && oneOff < on && dpsOff < dpsOn,
          "right-clicking an Undetermined Fate's slot switches it off alone; the major node stays on");
    check(hoverOn.contains("Deactivating this node alone: " + dpsPercent(dpsOff / dpsOn - 1.0)) &&
              hoverOff.contains("Activating this node alone: " + dpsPercent(dpsOn / dpsOff - 1.0)),
          "an Undetermined Fate slot's hover shows the DPS change for switching it off or on");
    page.toggleActive({1, Part::Extra, 1});
    page.toggleActive({1, Part::Undetermined, 0});   // holds an Undetermined Fate: nothing of its own to switch
    check(critLines() == on - 2 * (on - oneOff) && witch.contains("undetermined") &&
              witch["undetermined_off"] == nlohmann::json::array({0, 1}),
          "each Undetermined Fate slot switches by itself; the Undetermined Fate stays");
    page.toggleActive({1, Part::Extra, 0});
    page.toggleActive({1, Part::Extra, 1});
    check(!witch.contains("undetermined_off") && witch["lines"] == linesOn, "switched back on, the slots give their lines again");

    // The empty slot's own +6% damage.
    nlohmann::json plain = pactHoverBuild(youga);
    PactEditor::writeLines(plain, data.pactspirits, data.fates);
    page.setBuild(&plain);
    auto damageLine = [&plain] {
        const auto& l = plain["pactspirits"][1]["lines"];
        return std::find(l.begin(), l.end(), "+6% damage") != l.end();
    };
    const bool before = damageLine();
    page.toggleActive({1, Part::Undetermined, 0});
    check(before && !damageLine() && plain["pactspirits"][1]["undetermined_off"] == nlohmann::json::array({-1}) &&
              !plain["pactspirits"][1].contains("active"),
          "the empty Undetermined slot's +6% damage switches off by itself");
    page.waitForDps();
}

// Pactspirits: older entries keep their lines, levels change only the major node, fates replace nodes,
// the empty Undetermined slot gives +6% damage, and a Dual Kismet needs a second copy on the page.
void checkPactspirits(const Selftest& self) {
    const CraftData& data = self.data;
    const tob::GameData& game = self.game;
    const std::filesystem::path& dataDir = self.dataDir;
    const double before = self.yougaDps;
    nlohmann::json pactBuild = readJson(dataDir / "builds" / "youga_ultimate_one.json");
    PactEditor pacts(data.pactspirits, data.fates);
    pacts.setBuild(&pactBuild);
    check(std::abs(mainSkillDps(game, pactBuild) - before) <= before * 1e-9,
          "same DPS after the Pactspirits tab loads the build");
    std::string dual, micro;
    for (const auto& f : data.fates) {
        if (dual.empty() && f.value("kind", "") == "Dual Kismet") dual = f.value("name", "");
        if (micro.empty() && f.value("kind", "") == "Micro Fate") micro = f.value("name", "");
    }
    nlohmann::json page = {{"pactspirits", nlohmann::json::array()}};
    page["pactspirits"].push_back({{"name", "Dreamweaver"}, {"kind", "pact"}, {"level", 1},
                                   {"fates", {{"0", {{"name", micro}, {"values", nlohmann::json::array()}}},
                                              {"6", {{"name", dual}, {"values", nlohmann::json::array()}}}}}});
    PactEditor::writeLines(page, data.pactspirits, data.fates);
    const auto& lines = page["pactspirits"][0]["lines"];
    check(std::find(lines.begin(), lines.end(), "+6% damage") != lines.end() &&
              std::find(lines.begin(), lines.end(), "+6% Minion Damage") != lines.end(),
          "empty Undetermined slot gives +6% damage and +6% Minion Damage");
    const auto& dw = data.pactspirits["Dreamweaver"];
    check(lines[0] == dw["levels"]["1"][0], "level 1 major node is used");
    const std::size_t single = lines.size();
    check(!PactEditor::problems(page, data.fates).isEmpty(), "a lone Dual Kismet is reported");
    page["pactspirits"].push_back({{"name", "Awooawoo - Violet"}, {"kind", "pact"}, {"level", 6},
                                   {"fates", {{"7", {{"name", dual}, {"values", nlohmann::json::array()}}}}}});
    nlohmann::json withoutDual = page;
    withoutDual["pactspirits"][1]["fates"] = nlohmann::json::object();
    PactEditor::writeLines(withoutDual, data.pactspirits, data.fates);
    PactEditor::writeLines(page, data.pactspirits, data.fates);
    // The pair's effect is written with its second copy (one replaced node, at least one effect line).
    check(page["pactspirits"][0]["lines"].size() == single &&
              page["pactspirits"][1]["lines"].size() >= withoutDual["pactspirits"][1]["lines"].size(),
          "a paired Dual Kismet applies");
    const auto& paired = page["pactspirits"][1]["lines"];
    check(std::none_of(paired.begin(), paired.end(), [](const nlohmann::json& l) {
              return l.get<std::string>().find("on the same pact page") != std::string::npos;
          }),
          "the Dual Kismet pairing header is not passed to the engine");
    check(PactEditor::problems(page, data.fates).isEmpty(), "a paired Dual Kismet is not reported");
    {   // A pair gives its effect once (owner): Mia's Preserver of Eternity has two Fish in a Cage.
        nlohmann::json miaFirst = readJson(dataDir / "builds" / "Mia_Sage.json");
        PactEditor::writeLines(miaFirst, data.pactspirits, data.fates);
        int immune = 0;
        for (const auto& p : miaFirst["pactspirits"])
            for (const auto& l : p["lines"]) immune += l == "Immune to Elemental Ailments";
        check(immune == 1, "a Dual Kismet pair gives its effect once");
    }
    {   // Kismet: Star Trail: +45% for the Micro Fates on its own branch only (Girth's page, 2026-11-01).
        nlohmann::json trail = {{"pactspirits", nlohmann::json::array()}};
        trail["pactspirits"].push_back({{"name", "Kitty Express"}, {"kind", "pact"}, {"level", 6},
                                        {"fates", {{"1", {{"name", "Micro Fate: Fire Resistance"}, {"values", {6.0}}}},
                                                   {"6", {{"name", "Kismet: Star Trail"}, {"values", nlohmann::json::array()}}}}}});
        trail["pactspirits"].push_back({{"name", "Red Umbrella"}, {"kind", "pact"}, {"level", 1},
                                        {"fates", {{"4", {{"name", "Micro Fate: Fire Resistance"}, {"values", {7.0}}}}}}});
        PactEditor::writeLines(trail, data.pactspirits, data.fates);
        auto has = [&](int i, const std::string& l) {
            const auto& ls = trail["pactspirits"][i]["lines"];
            return std::find(ls.begin(), ls.end(), l) != ls.end();
        };
        check(has(0, "+8.7% Fire Resistance") && has(1, "+7% Fire Resistance") && has(0, "+12% Attack Damage") &&
                  !has(0, "+45% for the effects of Micro Fates in the same Pact Branch"),
              "Star Trail boosts the Micro Fates on its own branch");
    }
    {   // Several Star Trails on one branch add (owner, 2026-11-01): 3 are +135%, so +6% reads +14.1%.
        const nlohmann::json trailFate = {{"name", "Kismet: Star Trail"}, {"values", nlohmann::json::array()}};
        nlohmann::json trail = {{"pactspirits", nlohmann::json::array()}};
        trail["pactspirits"].push_back({{"name", "Kitty Express"}, {"kind", "pact"}, {"level", 6},
                                        {"fates", {{"1", {{"name", "Micro Fate: Fire Resistance"}, {"values", {6.0}}}},
                                                   {"6", trailFate}, {"7", trailFate}, {"8", trailFate}}}});
        PactEditor::writeLines(trail, data.pactspirits, data.fates);
        const auto& ls = trail["pactspirits"][0]["lines"];
        check(std::find(ls.begin(), ls.end(), "+14.1% Fire Resistance") != ls.end(),
              "three Star Trails on one branch add (x2.35)");
    }
    {   // The Undetermined Fate's slots are part of the branch (owner, 2026-11-01): a Star Trail there boosts the
        // branch's Micro Fates, and a node's Star Trail boosts the slots' Micro Fates.
        const nlohmann::json trailFate = {{"name", "Kismet: Star Trail"}, {"values", nlohmann::json::array()}};
        const nlohmann::json fire6 = {{"name", "Micro Fate: Fire Resistance"}, {"values", {6.0}}};
        nlohmann::json trail = {{"pactspirits", nlohmann::json::array()}};
        trail["pactspirits"].push_back({{"name", "Kitty Express"}, {"kind", "pact"}, {"level", 6},
                                        {"fates", {{"1", fire6}}},
                                        {"undetermined", {{"variant", "1 Medium"}, {"slots", {trailFate}}}}});
        trail["pactspirits"].push_back({{"name", "Red Umbrella"}, {"kind", "pact"}, {"level", 6},
                                        {"fates", {{"6", trailFate}}},
                                        {"undetermined", {{"variant", "1 Micro"}, {"slots", {fire6}}}}});
        PactEditor::writeLines(trail, data.pactspirits, data.fates);
        auto has = [&](int i, const std::string& l) {
            const auto& ls = trail["pactspirits"][i]["lines"];
            return std::find(ls.begin(), ls.end(), l) != ls.end();
        };
        check(has(0, "+8.7% Fire Resistance") && has(1, "+8.7% Fire Resistance") &&
                  !has(0, "+45% for the effects of Micro Fates in the same Pact Branch"),
              "the Undetermined slots are part of the Star Trail's branch");
    }
    std::cout << "Pact page lines: " << page["pactspirits"][0]["lines"].dump() << "\n";
    {   // The in-game style page: clicking a node edits it beside the board.
        PactEditor shown(data.pactspirits, data.fates);
        shown.setBuild(&page);
        auto choose = [&](const char* variant) {   // an Undetermined Fate, as a click on its tile
            auto* kinds = shown.findChild<QListWidget*>("undetermined");
            for (int i = 0; i < kinds->count(); ++i)
                if (kinds->item(i)->data(Qt::UserRole) == variant) return emit kinds->itemClicked(kinds->item(i));
        };
        using Part = PactEditor::Part;
        // The Fate inventory: a click on a tile puts that Fate in the slot.
        auto* inventory = shown.findChild<QListWidget*>("fateInventory");
        auto tile = [&](const std::string& name) -> QListWidgetItem* {
            for (int i = 0; i < inventory->count(); ++i)
                if (inventory->item(i)->data(Qt::UserRole).toString() == QString::fromStdString(name)) return inventory->item(i);
            return nullptr;
        };
        auto shownTiles = [&] {
            int n = 0;
            for (int i = 0; i < inventory->count(); ++i) n += !inventory->item(i)->isHidden();
            return n;
        };
        auto label = [&](const char* name) { return shown.findChild<QLabel*>(name)->text(); };
        shown.select({0, Part::Node, 2});   // Dreamweaver's Micro node 3
        if (const char* shot = env("TOB_FATE_SHOT")) {   // optional: the inventory as the window shows it
            shown.show();
            for (const int width : {1400, 1650, 1900, 2300}) {   // the rows fill the width at each
                shown.resize(width, 900);
                QApplication::processEvents();
                inventory->parentWidget()->grab().save(QString(shot).replace(".png", QString("_%1.png").arg(width)));
            }
            shown.hide();
        }
        check(label("nodeText").contains("Original node"), "an empty node shows its original node");
        check(tile(micro) && std::all_of(data.fates.begin(), data.fates.end(), [&](const nlohmann::json& f) {
                  return (f.value("slot", "") == "micro") == (tile(f.value("name", "")) != nullptr);
              }), "a Micro node's inventory holds every Micro Fate and nothing else");
        const int allMicro = shownTiles();
        shown.findChild<QLineEdit*>("fateSearch")->setText("fire res");
        check(shownTiles() >= 1 && shownTiles() < allMicro && !tile("Micro Fate: Fire Resistance")->isHidden(),
              "the inventory search filters the Fates");
        shown.findChild<QLineEdit*>("fateSearch")->clear();
        check(shownTiles() == allMicro, "clearing the search shows every Fate again");
        emit inventory->itemClicked(tile(micro));
        check(page["pactspirits"][0]["fates"].contains("2") && page["pactspirits"][0]["fates"]["2"]["name"] == micro,
              "a Micro Fate put on a clicked Micro node");
        check(label("nodeText").contains(QString::fromStdString(micro)) && !label("nodeText").contains("Original node"),
              "a node with a Fate shows the Fate");
        shown.findChild<QPushButton*>("fateRemove")->click();
        check(!page["pactspirits"][0]["fates"].contains("2"), "the original node comes back");
        shown.select({0, Part::Node, 6});   // a Medium node: the kind tabs filter
        auto* kinds = shown.findChild<QTabBar*>("fateKinds");
        kinds->setCurrentIndex(2);   // Kismet
        bool onlyKismets = shownTiles() > 0;
        for (int i = 0; i < inventory->count(); ++i)
            if (!inventory->item(i)->isHidden()) onlyKismets = onlyKismets && inventory->item(i)->data(Qt::UserRole + 1) == "Kismet";
        check(onlyKismets, "a Medium node's Kismet tab shows only Kismets");
        kinds->setCurrentIndex(0);
        shown.select({1, Part::Undetermined, 0});
        choose("1 Medium + 2 Micro");
        check(page["pactspirits"][1]["undetermined"]["variant"] == "1 Medium + 2 Micro", "an Undetermined Fate on the clicked slot");
        choose("2 Medium + 1 Micro");   // a player's report, 2026-12-30: it was missing
        const nlohmann::json widest = page["pactspirits"][1]["undetermined"];
        choose("1 Medium + 2 Micro");
        check(widest["variant"] == "2 Medium + 1 Micro", "the Undetermined Fate with 2 Medium and 1 Micro slots can be picked");
        std::string medium;
        for (const auto& f : data.fates)
            if (medium.empty() && f.value("kind", "") == "Medium Fate") medium = f.value("name", "");
        shown.select({1, Part::Extra, 0});
        emit inventory->itemClicked(tile(medium));
        check(page["pactspirits"][1]["undetermined"]["slots"][0]["name"] == medium, "a Medium Fate in the extra Medium slot");
        const auto& awoo = page["pactspirits"][1]["lines"];
        check(std::any_of(awoo.begin(), awoo.end(), [&](const nlohmann::json& l) {
                  return l.get<std::string>().find("+6% damage") == std::string::npos;
              }) && std::find(awoo.begin(), awoo.end(), "+6% damage") == awoo.end(),
              "an Undetermined Fate replaces the +6% damage");
        shown.select({2, Part::Node, 3});   // nothing chosen there: falls back to the portrait
        // The Pactspirit inventory: a click on a tile puts that Pactspirit on the portrait.
        auto* pactInventory = shown.findChild<QListWidget*>("pactInventory");
        auto pactTile = [&](const QString& name) -> QListWidgetItem* {
            for (int i = 0; i < pactInventory->count(); ++i)
                if (pactInventory->item(i)->data(Qt::UserRole).toString() == name) return pactInventory->item(i);
            return nullptr;
        };
        check(pactInventory && pactTile("Dreamweaver") && pactInventory->count() > 50, "the Pactspirit inventory lists them");
        shown.findChild<QLineEdit*>("pactSearch")->setText("kitty exp");
        int visible = 0;
        for (int i = 0; i < pactInventory->count(); ++i) visible += !pactInventory->item(i)->isHidden();
        check(visible == 1 && !pactTile("Kitty Express")->isHidden(), "the Pactspirit search finds one by name");
        shown.findChild<QLineEdit*>("pactSearch")->clear();
        // A player's request, 2026-12-31: those on another portrait are left out, the picked portrait's own stays.
        emit pactInventory->itemClicked(pactTile("Kitty Express"));
        const bool ownShown = !pactTile("Kitty Express")->isHidden() && pactTile("Dreamweaver")->isHidden();
        shown.select({0, Part::Portrait, 0});
        check(ownShown && pactTile("Kitty Express")->isHidden(), "the inventory leaves out the Pactspirits on other portraits");
        shown.select({2, Part::Portrait, 0});
        emit pactInventory->itemClicked(pactTile("Dreamweaver"));   // twice, as an older build may have it
        check(page["pactspirits"][2]["name"] == "Dreamweaver" && page["pactspirits"][2]["kind"] == "pact" &&
                  page["pactspirits"][2]["level"] == 6,
              "a Pactspirit chosen from an empty portrait, at level 6");
        check(!PactEditor::problems(page, data.fates).filter("equipped 2 times").isEmpty(), "the same Pactspirit twice is reported");
        shown.findChild<QPushButton*>("level3")->click();
        check(page["pactspirits"][2]["level"] == 3 && shown.findChild<QPushButton*>("level3")->isChecked(),
              "the level 3 button sets level 3");
        shown.findChild<QPushButton*>("level6")->click();
        {   // Deactivating a node takes it and the ones after it on the chain; their lines go.
            const auto full = page["pactspirits"][2]["lines"];
            shown.toggleActive({2, Part::Node, 2});   // right-click Micro 3, the fourth on the chain (Micro 1, 2, Medium 1, Micro 3)
            const auto& cut = page["pactspirits"][2]["lines"];
            check(page["pactspirits"][2]["active"] == 3 && cut.size() < full.size() &&
                      std::find(cut.begin(), cut.end(), "+6% damage") == cut.end(),
                  "a deactivated node takes the rest of its chain, the Undetermined slot's +6% damage too");
            shown.toggleActive({2, Part::Node, 7});   // right-click Medium 2 (sixth on the chain), inactive
            check(page["pactspirits"][2]["active"] == 6, "right-clicking an inactive node activates the chain up to it");
            shown.toggleActive({2, Part::Major, 0});
            check(!page["pactspirits"][2].contains("active") && page["pactspirits"][2]["lines"] == full,
                  "activating the major node activates the whole chain again");
        }
        if (const char* shot = env("TOB_PACT_SHOT")) {
            theme::apply("game", theme::Shape::Soft);   // as a fresh install shows it
            emit pactInventory->itemClicked(pactTile("Kitty Express"));   // on the third portrait, still picked
            shown.toggleActive({0, Part::Node, 4});   // the first Pactspirit's chain off from Micro 5 on, for the picture
            shown.select({2, Part::Portrait, 0});
            shown.resize(1500, 900);
            shown.show();
            for (int k = 0; k < 3; ++k) QApplication::processEvents();
            shown.grab().save(QString(shot).replace(".png", "_portrait.png"));
            // Hover cards: the mouse over an inventory tile, then the card window that shows saved.
            auto hoverShot = [&](QListWidget* list, QListWidgetItem* item, const QString& suffix) {
                if (!item) return;
                list->scrollToItem(item);
                QApplication::processEvents();
                const QPointF at = list->visualItemRect(item).center();
                QMouseEvent move(QEvent::MouseMove, at, list->viewport()->mapToGlobal(at), Qt::NoButton, Qt::NoButton,
                                 Qt::NoModifier);
                QApplication::sendEvent(list->viewport(), &move);
                for (int k = 0; k < 3; ++k) QApplication::processEvents();
                for (QWidget* w : QApplication::topLevelWidgets())
                    if (w != &shown && w->isVisible() && (w->windowFlags() & Qt::ToolTip) == Qt::ToolTip)
                        w->grab().save(QString(shot).replace(".png", "_card_" + suffix + ".png"));
            };
            hoverShot(pactInventory, pactTile("Kitty Express"), "pactspirit");
            shown.select({1, Part::Extra, 0});
            for (int k = 0; k < 3; ++k) QApplication::processEvents();
            for (const auto& [kind, rarity] : {std::pair{"Kismet", "Legendary"}, {"Medium Fate", "Rare"}, {"Medium Fate", "Magic"},
                                               {"Dual Kismet", "Legendary"}})
                for (const auto& f : data.fates)
                    if (f.value("kind", "") == kind && f.value("rarity", "") == rarity) {
                        hoverShot(inventory, tile(f.value("name", "")), QString("%1_%2").arg(kind, rarity).replace(' ', '_'));
                        break;
                    }
            shown.resize(1500, 900);
            shown.show();
            for (int k = 0; k < 3; ++k) QApplication::processEvents();   // let the side panel settle
            shown.grab().save(shot);
            shown.resize(1000, 620);
            for (int k = 0; k < 3; ++k) QApplication::processEvents();
            shown.grab().save(QString(shot).replace(".png", "_small.png"));
        }
    }
}

// What the Follower tab writes for the Mystic Spread stacks (owner, 2026-12-30).
void checkMysticSpread(const CraftData& data, const tob::GameData& game) {
    const auto written = [&](const char* second, nlohmann::json supports, nlohmann::json others = nlohmann::json::array()) {
        nlohmann::json b = {{"follower", {{"letter", {{"title", "Ishtar Chant of Conquest"}, {"rarity", "ULT"}, {"slots", 2}}},
                                          {"innate", {{"name", second}, {"supports", std::move(others)}}},
                                          {"skills", {{{"name", "Origin Tartarus: Arcane Circle III"}, {"supports", std::move(supports)}}}}}}};
        FollowerEditor::writeLines(b, data.followers, game.skills);
        return b["follower"].value("mystic_spread", nlohmann::json::object());
    };
    const nlohmann::json meteor = written("Tartarus: Blazing Meteor III", {"Cooldown Reduction", "Transmutation"});
    check(std::abs(meteor.value("every", 0.0) - 6.0 / 1.3) < 1e-9 && std::abs(meteor.value("chance", 0.0) - 0.8) < 1e-9 && meteor.value("bursts", false),
          "Mystic Spread: the circle's cooldown, Spell Expansion's chance, and Blazing Meteor bursts");
    check(!written("Tartarus: Lightning Storm III", nlohmann::json::array()).value("bursts", true), "a follower skill with a cooldown does not Spell Burst");
    check(!written("Tartarus: Blazing Meteor III", nlohmann::json::array(), {"Burst Overload"}).value("bursts", true),
          "nor one with Burst Overload");
}

// Follower: older files keep their player lines; a letter brings its own lines, the innate skill and Origin
// skills; lines are ticked by the allies / enemy-debuff rule and can be overridden.
void checkFollowerTab(const Selftest& self) {
    const CraftData& data = self.data;
    const tob::GameData& game = self.game;
    const std::filesystem::path& dataDir = self.dataDir;
    const double before = self.yougaDps;
    nlohmann::json followBuild = readJson(dataDir / "builds" / "youga_ultimate_one.json");
    FollowerEditor follow(data.followers, game.skills);
    follow.setBuild(&followBuild);
    check(std::abs(mainSkillDps(game, followBuild) - before) <= before * 1e-9,
          "same DPS after the Follower tab loads the build");
    // Youga's follower as older files wrote it, custom lines and no letter: kept as written, same DPS.
    nlohmann::json legacy = followBuild;
    legacy["follower"] = {{"name", "Witch Rat"}, {"player_lines", {"+40% Projectile Speed"}},
                          {"projectile_amplification_stacks", 40}, {"ailments", {"Trauma", "Ignite", "Wilt", "Numbed"}}};
    follow.setBuild(&legacy);
    check(legacy["follower"]["player_lines"] == nlohmann::json{"+40% Projectile Speed"}, "older follower lines kept");
    check(std::abs(mainSkillDps(game, legacy) - before) <= before * 1e-9,
          "an older file's follower gives the same DPS");
    follow.setBuild(&followBuild);
    {
        // Change Follower, as the owner does: the follower with its Initial Skill; its hexes show.
        const int last = static_cast<int>(data.followers["letters"].size()) - 1;
        const std::string initial = data.followers["letters"][last]["skills"][0].get<std::string>();
        follow.show();
        follow.chooseFollower(last, QString::fromStdString(initial));
        QApplication::processEvents();
        const QStringList hexes = follow.slotSkills();
        check(followBuild["follower"].contains("letter") && !hexes.isEmpty() && hexes.front().toStdString() == initial,
              "Change Follower sets the follower and its Initial Skill");
        follow.hide();
    }
    nlohmann::json rat ={{"follower", {{"letter", {{"title", "Robin Hood Rampaging Rat"}, {"rarity", "ULT"}, {"slots", 2}}},
                                        {"innate", {{"name", "Tartarus: Swift Shadow Raid III"}, {"supports", {"Additional Ignite"}}}},
                                        {"skills", {{{"name", "Origin Tartarus: Ice Shot III"}, {"supports", {"Silence"}}, {"tempered", "Synergy Blessing"}, {"stacks", 40}}}}}}};
    FollowerEditor::writeLines(rat, data.followers, game.skills);
    const auto& lines = rat["follower"]["player_lines"];
    auto has = [&](const std::string& t) { return std::find(lines.begin(), lines.end(), t) != lines.end(); };
    // Its own Projectile Skill's crits hold it (owner, 2026-12-26): 5% of Ice Shot's uses, or all of them.
    const std::string onCrit = "+12% additional damage taken by enemies for 1s when a Projectile Skill lands a Critical Strike";
    const auto critUptime = [&](nlohmann::json supports) {
        nlohmann::json alone = {{"follower", {{"letter", rat["follower"]["letter"]},
                                              {"innate", {{"name", "Origin Tartarus: Ice Shot III"}, {"supports", std::move(supports)}}}}}};
        FollowerEditor::writeLines(alone, data.followers, game.skills);
        for (const auto& l : alone["follower"]["player_lines"])
            if (l.is_string() ? l == onCrit : l.value("text", "") == onCrit) return l.is_string() ? 1.0 : l.value("uptime", 1.0);
        return -1.0;
    };
    check(std::abs(critUptime({"Silence"}) - (1.0 - std::pow(0.95, 5.0))) < 1e-9, "an enemy debuff on the letter is up as often as Ice Shot crits");
    check(critUptime({"Critical Strike Rating Increase"}) == 1.0, "and all the time when Ice Shot always crits");
    check(!has("+2 Projectile Quantity"), "the follower's own Projectile Quantity does not");
    check(has("+6% damage for each stack of any Blessing you have"), "a tempered mod comes from the tempering pool");
    check(rat["follower"]["ailments"] == nlohmann::json{"Ignite"}, "Additional Ignite makes the follower apply Ignite");
    check(rat["follower"].value("projectile_amplification_stacks", 0) == 40, "an older file's Projectile Amplification stacks are kept");
    {
        nlohmann::json config = rat;   // the Config's stacks win; with a follower that gives none they do nothing
        config["config"]["vars"]["projectile amplification"] = 25;
        check(tob::loadBuild(game, config).config.varOr("projectile amplification", 0.0) == 25.0, "the Config sets the Projectile Amplification stacks");
        check(tob::loadBuild(game, config).followerAmplification, "Ice Shot gives Projectile Amplification");
        // Worked out when neither says (owner, 2026-12-26): Ice Shot's 1 + 2 Projectiles in turn with Swift Shadow Raid, 2.5 uses a second for 4 s.
        config["config"]["vars"].erase("projectile amplification");
        config["follower"]["skills"][0].erase("stacks");
        const auto held = [&](nlohmann::json supports, const char* innate = "Tartarus: Swift Shadow Raid III") {
            config["follower"]["innate"]["name"] = innate;
            config["follower"]["skills"][0]["supports"] = std::move(supports);
            FollowerEditor::writeLines(config, data.followers, game.skills);
            return tob::loadBuild(game, config).config.varOr("projectile amplification", 0.0);
        };
        check(held({"Jump"}) == 30.0, "without set stacks they come from the follower's use rate and Projectiles");
        check(held({"Multiple Projectiles"}) == 40.0, "at most 40");
        check(held({"Jump"}, "Tartarus: Blink III") == 40.0, "Blink takes little of its time");
        config["config"]["vars"]["projectile amplification"] = 25;
        check(held({"Jump"}) == 25.0, "the Config's stacks win over the follower's own");
        config["follower"] = {{"letter", rat["follower"]["letter"]}};
        check(!tob::loadBuild(game, config).followerAmplification, "without the skill there is no Projectile Amplification");
    }
    check(data.followers["mods"]["Origin Tartarus: Ice Shot III"]["drop"].dump().find("Synergy Blessing") == std::string::npos,
          "tempering mods do not drop");
    check(has("+ 40% Projectile Speed for this unit and allies for 4s when casting this skill"), "an allies buff reaches the player");
    rat["follower"]["line_choices"]["Robin Hood Rampaging Rat|+2 Projectile Quantity"] = true;
    FollowerEditor::writeLines(rat, data.followers, game.skills);
    check(has("+2 Projectile Quantity"), "a ticked line is added");
    checkFollowerLines(data.followers, game.skills);
    {
        nlohmann::json shout = {{"follower", {{"letter", rat["follower"]["letter"]},
                                              {"innate", {{"name", "Tartarus: Fearless Warcry III"}}}}}};
        FollowerEditor::writeLines(shout, data.followers, game.skills);
        const auto& shoutLines = shout["follower"]["player_lines"];
        const bool scaled = std::any_of(shoutLines.begin(), shoutLines.end(), [](const nlohmann::json& l) {
            return l.is_object() && l.value("text", "") == "+160% Attack Critical Strike Rating for allies" &&
                   std::abs(l.value("uptime", 0.0) - 0.75) < 1e-9 && l.value("skill", "") == "Tartarus: Fearless Warcry III" && l.value("duration", 0.0) == 3.0 && l.value("cooldown", 0.0) == 4.0;
        });
        check(scaled, "the warcry's ally buff is written with its uptime and its skill's cycle (the Dummy's)");
        const tob::BuildState state = tob::loadBuild(game, shout);
        const bool counted = std::any_of(state.mods.mods().begin(), state.mods.mods().end(), [](const tob::Mod& m) {
            return m.source.starts_with("Follower") && std::abs(m.value - 120.0) < 1e-9;
        });
        check(counted, "the engine counts the buff at 75%: +120% Attack Critical Strike Rating");
    }
    {   // Girth's Mammoth (owner, 2026-11-01): Raging Warcry (4 s cooldown, 1/3 s a cast) takes 1/12 of the time and
        // Icy Blade and Thunder Slash take turns, each at 10 attacks a second with Instant Judgment (+100% additional):
        // Icy Blade 4.58 attacks a second at 50% Steep Strike chance (Raging Slash), 9.17 Steep Strikes and 9.17
        // Sweep Slashes in 4 s.
        nlohmann::json girth = readJson(dataDir / "builds" / "Girth_Rosa.json");
        const nlohmann::json saved = girth["follower"];
        FollowerEditor::writeLines(girth, data.followers, game.skills);
        const auto& f = girth["follower"];
        const double icy = (1.0 - 1.0 / 12.0) / 0.2;
        check(std::abs(f.value("steep_strikes_recently", 0.0) - icy * 2.0) < 1e-9 &&
                  std::abs(f.value("sweep_slashes_recently", 0.0) - icy * 2.0) < 1e-9,
              "the follower's Steep Strikes and Sweep Slashes in the last 4 s");
        check(f["player_lines"] == saved["player_lines"], "Girth's follower lines are what the editor writes");
    }
    check(FollowerEditor::problems(rat, data.followers, game.skills).isEmpty(), "a Witch Rat Origin skill fits");
    check(std::none_of(lines.begin(), lines.end(), [](const nlohmann::json& l) {
              return (l.is_string() ? l.get<std::string>() : l.value("text", "")).find("for Followers while being Silenced") !=
                     std::string::npos;
          }),
          "a support that only helps followers stays off");
    rat["follower"]["skills"][0]["name"] = "Tartarus: Lightning Storm III";
    check(FollowerEditor::problems(rat, data.followers, game.skills).isEmpty(), "a regular Tartarus skill can be equipped");
    rat["follower"]["skills"][0]["name"] = "Origin Tartarus: Ice Shot III";
    rat["follower"]["skills"].push_back({{"name", "Origin Tartarus: Ice Shot II"}});
    rat["follower"]["skills"].push_back({{"name", "Origin Tartarus: Ice Shot I"}});
    check(!FollowerEditor::problems(rat, data.followers, game.skills).isEmpty(), "too many equipped skills are reported");
    std::cout << "Follower lines: " << lines.dump() << "\n";
    // The game-style tab (owner, 2026-10-31): a Skill Slot's Tartarus panel greys another type's skills and a
    // second Origin skill; equipping one and picking its support and tempered mod write the follower.
    {
        rat["follower"]["skills"] = nlohmann::json::array({rat["follower"]["skills"][0]});
        FollowerEditor shown(data.followers, game.skills);
        shown.setBuild(&rat);
        shown.resize(1400, 900);
        shown.show();
        QApplication::processEvents();
        const char* shot = env("TOB_FOLLOWER_SHOT");
        const QString shotBase = shot ? QString(shot).chopped(4) : QString();
        if (shot) shown.grab().save(shot);
        shown.showSkillCard(1);
        QApplication::processEvents();
        const bool cardShown = shown.skillCard()->isVisible();
        if (shot && cardShown) shown.skillCard()->grab().save(shotBase + "_card.png");
        shown.openSlot(2);
        QApplication::processEvents();
        const auto choices = shown.tartarusChoices();
        QString originWhy, otherWhy, open;
        for (const auto& c : choices) {
            if (c.name.startsWith("Origin") && c.why == "Max 1 Origin Tartarus Skill") originWhy = c.why;
            if (c.why.startsWith("Not a") && otherWhy.isEmpty()) otherWhy = c.why;
            if (!c.name.startsWith("Origin") && c.why.isEmpty() && open.isEmpty()) open = c.name;
        }
        shown.equip(open);
        const std::string firstDrop = data.followers["mods"][open.toStdString()]["drop"][0].value("name", "");
        const std::string firstTemper = data.followers["mods"][open.toStdString()]["temper"][0].value("name", "");
        shown.pickMod(0, QString::fromStdString(firstDrop));
        shown.pickMod(2, QString::fromStdString(firstTemper));
        QApplication::processEvents();
        if (shot) shown.grab().save(shotBase + "_panel.png");
        const auto second = rat["follower"]["skills"].size() > 1 ? rat["follower"]["skills"][1] : nlohmann::json::object();
        shown.setCategory("Fire");
        const auto fire = shown.tartarusChoices();
        const bool fireOnly = !fire.empty() && std::all_of(fire.begin(), fire.end(), [&](const FollowerEditor::Choice& c) {
            const auto tags = game.skills[c.name.toStdString()]["tags"];
            return std::find(tags.begin(), tags.end(), "Fire") != tags.end();
        });
        shown.setCategory("All");
        shown.searchTartarus("Black Hole");
        const auto found = shown.tartarusChoices();
        const bool searched = !found.empty() && std::all_of(found.begin(), found.end(), [](const FollowerEditor::Choice& c) {
            return c.name.contains("Black Hole");
        });
        shown.searchTartarus({});
        QDialog* change = shown.changeFollowerDialog();
        change->show();
        QApplication::processEvents();
        const int tiles = static_cast<int>(change->findChildren<ItemTile*>().size());
        if (shot) change->grab().save(shotBase + "_change.png");
        delete change;
        std::printf("    follower tab: %d choices, origin '%s', other '%s', equipped %s + %s / %s, %d follower tiles\n",
                    int(choices.size()), qPrintable(originWhy), qPrintable(otherWhy), qPrintable(open), firstDrop.c_str(),
                    firstTemper.c_str(), tiles);
        check(cardShown && originWhy == "Max 1 Origin Tartarus Skill" && otherWhy == "Not a Witch Rat skill" && !open.isEmpty() &&
                  second.value("name", "") == open.toStdString() && second["supports"][0] == firstDrop &&
                  second.value("tempered", "") == firstTemper && fireOnly && searched &&
                  tiles == static_cast<int>(data.followers["letters"].size()),
              "Follower tab: hover card, Tartarus panel with its reasons and search, equipping, supports, tempering, Change Follower");
        // Another follower, or none, takes an older file's own lines and ticks with it (no page edits them any more).
        rat["follower"]["custom_lines"] = {"+10% damage"};
        rat["follower"]["line_choices"] = {{"a|b", true}};
        shown.chooseFollower(0, QString());
        check(!rat["follower"].contains("custom_lines") && !rat["follower"].contains("line_choices"), "another follower drops the old one's own lines");
        shown.chooseFollower(-1, QString());
        QApplication::processEvents();
        if (shot) shown.grab().save(shotBase + "_none.png");
        check(rat["follower"].value("name", "").empty() && !rat["follower"].contains("skills") && !rat["follower"].contains("innate") &&
                  rat["follower"].value("player_lines", nlohmann::json::array()).empty(),
              "Remove follower clears it with its skills and lines");
    }
}

// The panel's card of what a Pactspirit gives: every stat once, added up over its nodes, with where it comes from; it
// stays while a node is picked.
void checkPactGives(const CraftData& data) {
    const PactGives::Groups groups = {{"Medium nodes", {"+24% Attack Damage", "+2 to Max Feline Stimulant stacks"}},
                                      {"Micro nodes", {"+12% Attack Damage", "+12% Attack Damage", "+5% additional damage"}},
                                      {"Undetermined slot", {"+5% additional damage", "+6% damage"}}};
    const auto totals = PactGives::totals(groups);
    auto named = [&](const QString& name) -> const PactGives::Total* {
        for (const auto& t : totals)
            if (t.name == name) return &t;
        return nullptr;
    };
    const auto* attack = named("Attack Damage");
    const auto* damage = named("Damage");
    check(attack && attack->value == "+48%" && attack->from == "Medium nodes: +24%\nMicro nodes: +24%" && damage && damage->value == "+6%",
          "What a Pactspirit gives: a stat is shown once, added up, with where it comes from");
    check(std::none_of(totals.begin(), totals.end(), [](const auto& t) { return t.line.contains("+10% additional"); }) &&
              std::any_of(totals.begin(), totals.end(), [](const auto& t) { return t.name.isEmpty() && t.line.startsWith("+2 to Max"); }),
          "What a Pactspirit gives: \"additional\" lines are not added up, and a sentence stays whole");

    // Every battle Pactspirit: no line of its nodes is lost on the way to the card, and each says where it comes from.
    std::string lost;
    for (const auto& [name, pact] : data.pactspirits.items()) {
        if (pact.value("type", "") == "Drop") continue;
        nlohmann::json page;
        page["pactspirits"].push_back({{"name", name}, {"kind", "pact"}, {"level", 6}});
        std::vector<PactEditor::Groups> all;
        PactEditor::writeLines(page, data.pactspirits, data.fates, &all);
        QStringList nodes;
        for (std::size_t i = 1; i < all[0].size(); ++i) nodes << all[0][i].second;
        const auto shown = PactGives::totals({all[0].begin() + 1, all[0].end()});
        if (nodes.isEmpty() || static_cast<qsizetype>(shown.size()) != PactEditor::summed(nodes).size() ||
            std::any_of(shown.begin(), shown.end(), [](const auto& t) { return t.from.isEmpty(); }))
            lost += " " + name + ",";
    }
    check(lost.empty(), "What a Pactspirit gives: every node line of every Pactspirit is on the card" + lost);

    nlohmann::json page;
    page["pactspirits"].push_back({{"name", "Kitty Express"}, {"kind", "pact"}, {"level", 6}});
    PactEditor tab(data.pactspirits, data.fates);
    tab.setBuild(&page);
    auto* card = tab.findChild<QScrollArea*>("pactGives");
    auto texts = [&](bool valuesOnly) {
        QStringList out;
        for (const QLabel* l : card->widget()->findChildren<QLabel*>())
            if (!valuesOnly || l->property("part") == "value") out << l->text();
        return out;
    };
    const QStringList before = texts(true);
    tab.select({0, PactEditor::Part::Node, 0});
    const bool stays = card->isVisibleTo(&tab) && texts(true) == before && tab.findChild<QLabel*>("slotTitle")->text() == "Micro node 1";
    tab.toggleActive({0, PactEditor::Part::Major, 0});
    const bool off = texts(false).contains("Major node (deactivated)");
    tab.toggleActive({0, PactEditor::Part::Major, 0});
    check(before.contains("+48%") && stays && off && !texts(false).contains("Major node (deactivated)") && texts(true) == before,
          "What a Pactspirit gives: the card stays while a node is picked and says when the major node is off");
    check(card->minimumHeight() <= 90, "What a Pactspirit gives: the card scrolls in a short window");
    tab.select({1, PactEditor::Part::Portrait, 0});
    check(!card->isVisibleTo(&tab), "What a Pactspirit gives: an empty portrait shows no card");
}

// What the Upgrades tab asks of the Pactspirit page (fateSpots, newFate, put, linesOfFate, summed) against the lines
// the engine writes: a Micro Fate put in a node and in an Undetermined slot, then taken out.
void checkFateSpots(const CraftData& data, const nlohmann::json& youga) {
    const auto lines = [&](nlohmann::json& b) {
        PactEditor::writeLines(b, data.pactspirits, data.fates);
        QStringList out;
        for (const auto& l : b["pactspirits"][1]["lines"]) out << QString::fromStdString(l.get<std::string>());
        return out;
    };
    const auto fate = std::find_if(data.fates.begin(), data.fates.end(),
                                   [](const nlohmann::json& f) { return f.value("name", "") == "Micro Fate: Block Ratio"; });
    nlohmann::json b = youga;
    nlohmann::json& pact = b["pactspirits"][1];
    pact["undetermined"] = {{"variant", "1 Micro"}};
    pact["fates"].erase("1");
    const QStringList before = lines(b);
    const nlohmann::json entry = PactEditor::newFate(*fate);
    const QStringList gives = PactEditor::linesOfFate(data.fates, entry);
    bool ok = !gives.isEmpty() && entry.value("name", "") == "Micro Fate: Block Ratio";
    int tried = 0;
    for (const PactEditor::FateSpot& spot : PactEditor::fateSpots(pact, data.pactspirits)) {
        const bool extra = spot.part == PactEditor::Part::Extra;
        if (!extra && spot.index != 1) continue;
        ++tried;
        PactEditor::put(pact, spot, entry);
        const QStringList with = lines(b);
        for (const QString& l : gives) ok = ok && with.count(l) > before.count(l);
        for (const QString& l : spot.own) ok = ok && with.count(l) < before.count(l);
        ok = ok && (extra || !spot.own.isEmpty());
        PactEditor::put(pact, spot, nullptr);
        ok = ok && lines(b) == before;
    }
    check(ok && tried == 2 && PactEditor::summed({"+12% Attack Damage", "+12% Attack Damage"}) == QStringList{"+24% Attack Damage"},
          "the Fate slots the Upgrades tab fills give the lines the engine writes");
}

} // namespace

void selftestPacts(const Selftest& self) {
    checkMysticSpread(self.data, self.game);
    checkPactGives(self.data);
    const nlohmann::json youga = readJson(self.dataDir / "builds" / "youga_ultimate_one.json");
    checkPactspirits(self);
    checkFateDefaultRoll(self.data, youga);
    checkPactDefaultLevel(self.game, self.data, youga);
    checkPactKeepsFates(self.data, youga);
    checkFateSpots(self.data, youga);
    checkPactNodeAlone(self.game, self.data, youga);
    checkPactUndeterminedSwitch(self.game, self.data, youga);
    checkPactDpsLines(self.game, self.data, youga);
    checkPactHoverCards(self.game, self.data, youga);
    checkPactListDps(self.game, self.data, youga);
    checkFollowerTab(self);
}
