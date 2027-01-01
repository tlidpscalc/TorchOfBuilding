// The Upgrades tab (owner, 2026-12-25): the changes it tries are what the Crafter and the Skills tab make, and a set found
// gives the DPS it says once made.
#include "craft_selftest.h"

#include "UpgradeOptions.h"
#include "SkillCard.h"
#include "UpgradesPage.h"

#include "tob/Defence.h"
#include "tob/Upgrades.h"

#include <QAction>
#include <QApplication>
#include <QEnterEvent>
#include <QMenu>
#include <QSpinBox>
#include <QToolButton>
#include <QElapsedTimer>

#include <cmath>
#include <cstdio>
#include <iostream>
#include <set>

namespace {

const std::set<std::string> kGearOnly = {UpgradeOptions::kNoMemories, UpgradeOptions::kNoPacts, UpgradeOptions::kNoTalents};

// A build as the window has it: the Skills and Gear tabs tidy it on loading.
struct Tabs {
    SkillsEditor skills;
    GearEditor gear;
    nlohmann::json build;
    Tabs(const Selftest& self, const char* file)
        : skills(self.game.skills, self.game.traits), gear(self.data), build(readJson(self.dataDir / "builds" / file)) {
        skills.setBuild(&build);
        gear.setBuild(&build);
    }
    UpgradeOptions::Supports supports() {
        return [this](const std::string& kind, int index, int slot) { return skills.supportOptions(kind, index, slot); };
    }
};

// Each changed item, made again by the Crafter from its craft block, has the same lines and the same block. A Crafter
// window takes ~0.2 s, so only every 37th affix and 23rd legendary is made; dev: TOB_UPGRADES_SLICE=<k>/<n> makes slice k
// of n of them all (0/8 to 7/8 side by side). `half` 0 or 1: every other one of those made, -1: all of them.
void checkItems(const Selftest& self, const char* file, bool hasSupports, int half) {
    Tabs tabs(self, file);
    QElapsedTimer clock;
    clock.start();
    const UpgradeOptions options(self.data, self.game, tabs.build, tabs.supports(), kGearOnly);
    std::printf("    listed in %lld ms\n", static_cast<long long>(clock.elapsed()));
    // A corroded item's affixes cannot change (owner, 2026-12-25); a legendary can still take its place.
    nlohmann::json corroded = tabs.build;
    std::string slot;
    for (const UpgradeChange& c : options.changes())
        if (slot.empty() && c.kind == UpgradeChange::Kind::Affix) slot = c.slot;
    for (auto& item : corroded["items"])
        if (item.value("slot", "") == slot) item["craft"]["corrosion"] = "arrogance";
    const UpgradeOptions after(self.data, self.game, corroded, {}, kGearOnly);
    bool affix = false, legendary = false;
    for (const UpgradeChange& c : after.changes())
        if (c.slot == slot) (c.kind == UpgradeChange::Kind::Affix ? affix : legendary) = true;
    check(!slot.empty() && !affix && legendary && after.corroded().contains(QString::fromStdString(slot)),
          std::string("a corroded item's affixes are left alone, but a legendary can replace it (") + file + ")");
    std::size_t slice = 0, slices = 0;
    if (const char* part = env("TOB_UPGRADES_SLICE")) {
        const QStringList kn = QString(part).split('/');
        slice = kn.value(0).toULong();
        slices = kn.value(1).toULong();
    }
    std::size_t affixes = 0, legendaries = 0, supports = 0, wrong = 0, tried = 0, picked = 0;
    for (std::size_t i = 0; i < options.changes().size(); ++i) {
        const UpgradeChange& c = options.changes()[i];
        const bool isAffix = c.kind == UpgradeChange::Kind::Affix;
        std::size_t& count = isAffix ? affixes : c.kind == UpgradeChange::Kind::Legendary ? legendaries : supports;
        ++count;
        if (c.kind == UpgradeChange::Kind::Support) continue;
        if (slices > 0 ? i % slices != slice : (isAffix ? count % 37 : count % 23) != 0) continue;
        if (half >= 0 && picked++ % 2 != static_cast<std::size_t>(half)) continue;
        const auto build = options.with({static_cast<int>(i)});
        if (!build) continue;
        for (const auto& item : (*build)["items"]) {
            if (item.value("slot", "") != c.slot) continue;
            ++tried;
            const QString kind = c.slot.starts_with("Ring") ? QString("Ring") : QString::fromStdString(c.slot);
            const nlohmann::json again = CraftDialog(self.data, kind, item).item();
            // A Vorax item saved before its grafts kept their resolved lines gets them on the way: not the changes' doing.
            nlohmann::json mine = item["craft"], theirs = again["craft"];
            mine.erase("organ");
            theirs.erase("organ");
            if (again["lines"] == item["lines"] && mine == theirs) continue;
            if (++wrong <= 4)
                std::cout << "    " << c.slot << ": " << c.to.toStdString() << "\n      "
                          << nlohmann::json::diff(nlohmann::json{mine, item["lines"]}, nlohmann::json{theirs, again["lines"]}).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace).substr(0, 500) << "\n";
        }
    }
    std::printf("    %s: %zu affixes, %zu legendaries, %zu supports; %zu items made again, %zu differ\n", file, affixes, legendaries, supports,
                tried, wrong);
    check(tried > 20 && wrong == 0, std::string("the Upgrades tab's items are the Crafter's own (") + file + ")");
    check(affixes > 50 && legendaries > 20 && (supports > 20) == hasSupports, std::string("it tries affixes, legendaries and supports (") + file + ")");
}

// A build and the page that looks for its upgrades. One for all the searches of a build: it remembers the builds worked out.
struct Search {
    Tabs tabs;
    UpgradesPage page;
    Search(const Selftest& self, const char* file) : tabs(self, file), page(self.game, self.data, tabs.supports()) { page.setBuild(&tabs.build); }
};

void checkFind(const Selftest& self, const char* file, Search& search) {
    auto& [tabs, page] = search;
    QElapsedTimer clock;
    clock.start();
    page.findUpgrades();
    page.waitForTest();
    const double base = tob::buildDps(self.game, tabs.build);
    std::printf("    %s: %zu sets in %.1f s\n", file, page.sets().size(), static_cast<double>(clock.elapsed()) / 1000.0);
    std::printf("    %s\n", qPrintable(page.status()));
    std::fflush(stdout);
    bool same = !page.sets().empty() && std::abs(page.base() / base - 1.0) < 1e-9, helps = true, kept = true;
    for (std::size_t i = 0; i < page.sets().size(); ++i) {
        const auto& s = page.sets()[i];
        if (i < 3) {
            std::printf("      %+.1f%%%s%s\n", (s.set.dps / base - 1.0) * 100.0, s.set.needsAll(base) ? " (together only)" : "",
                        s.losses.isEmpty() ? "" : qPrintable(" costs " + s.losses));
            for (std::size_t k = 0; k < s.set.options.size(); ++k)
                std::printf("        %s  [alone %+.1f%%]\n", qPrintable(s.lines[static_cast<qsizetype>(k)]), (s.set.alone[k] / base - 1.0) * 100.0);
        }
        for (double d : s.set.without) helps = helps && !(d >= s.set.dps);
        // Made in the build and read by the tabs again, it gives the DPS the card says; the replaced items are still there.
        nlohmann::json made = page.withSet(i);
        kept = kept && made["inventory"].size() >= tabs.build["inventory"].size();
        for (const auto& old : tabs.build["inventory"])
            kept = kept && std::ranges::find(made["inventory"], old) != made["inventory"].end();
        SkillsEditor skills(self.game.skills, self.game.traits);
        GearEditor gear(self.data);
        skills.setBuild(&made);
        gear.setBuild(&made);
        const double now = tob::buildDps(self.game, made);
        if (std::abs(now / s.set.dps - 1.0) > 1e-9) {
            same = false;
            std::printf("      set %zu gives %.6g, not %.6g\n", i, now, s.set.dps);
        }
    }
    check(same, std::string("each set gives the DPS it says once made (") + file + ")");
    check(helps, std::string("every change of a set adds to it (") + file + ")");
    check(kept, std::string("the replaced items stay in the inventory (") + file + ")");
    // The build edited since: a set of the older one is not made.
    page.buildChanged();
    check(!page.applySet(0), std::string("a set of an older build cannot be applied (") + file + ")");
}

void checkStop(const Selftest& self) {
    Tabs tabs(self, "Mia_Sage_2.json");
    {
        UpgradesPage page(self.game, self.data, tabs.supports());
        page.setBuild(&tabs.build);
        page.findUpgrades();
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 300) QApplication::processEvents();
        clock.restart();
        // Closed while it runs.
    }
    check(true, "the tab closes while it looks for upgrades");
}

// Stat weights and part worth on the Myth build fill in, best first.
void checkTables(const Selftest& self) {
    const nlohmann::json myth = readJson(self.dataDir / "builds" / "youga_myth_test.json");
    UpgradesPage page(self.game, self.data, {});
    page.setBuild(&myth);
    page.calculate();
    page.waitForTest();
    const QStringList weights = page.weightRows(), parts = page.partRows();
    std::printf("    top weight: %s\n    top part: %s\n", qPrintable(weights.value(0)), qPrintable(parts.value(0)));
    bool witch = false;
    for (const QString& p : parts) witch = witch || (p.startsWith("Witch of the Night | Pactspirit") && p.endsWith("x1.635"));
    check(!weights.isEmpty() && weights.size() == static_cast<qsizetype>(tob::defaultUpgradeLines().size()) && witch,
          "the Upgrades tab weighs the default lines and each part (Witch of the Night x1.635)");
}

// Crafting cost: the owner's screenshots of a Priceless ring and two-handed weapon (2026-12-25) for the materials of a try, and the
// tables' rates for the tries.
void checkCosts() {
    CraftPrices prices;
    prices.fe = {{100200, 0.0004}, {200028, 0.05}, {200029, 0.23}, {200030, 11.4}};
    const auto job = [&](const char* library, int ilvl, bool two, int tier = 1, int rivals = 6) {
        return estimateCraft({library, tier, rivals, ilvl, two}, prices);
    };
    const auto takes = [](const std::optional<CraftEstimate>& e) {
        QStringList out;
        if (e) for (const CraftUse& use : e->uses) out << QString("%1 %2").arg(use.count).arg(craftMaterialName(use.id));
        return out.join(", ");
    };
    const auto basic = job("Basic", 100, true), advanced = job("Advanced", 100, true), ultimate = job("Ultimate", 100, true);
    check(prices.complete() && basic && advanced && ultimate && takes(basic) == "2 Flame Elementium, 20 Precious Ember" &&
              takes(advanced) == "6 Flame Elementium, 20 Matchless Ember" && takes(ultimate) == "60 Flame Elementium, 2 Ultimate Ember",
          "a try on a two-handed weapon takes what the game asks for");
    check(takes(job("Basic", 100, false)) == "1 Flame Elementium, 10 Precious Ember" && takes(job("Advanced", 100, false)) == "3 Flame Elementium, 10 Matchless Ember" &&
              takes(job("Ultimate", 100, false)) == "30 Flame Elementium, 1 Ultimate Ember",
          "and so does one on a ring");
    const auto near = [](double a, double b) { return std::abs(a - b) < 1e-6 * b; };
    check(near(job("Ultimate", 100, false)->total(), 41.4 / 0.05) && near(job("Advanced", 86, false)->total(), 4.15 / 0.0333) &&
              near(job("Basic", 82, false, 2)->total(), 0.052 / 0.035) &&
              near(job("Basic", 86, false, 2, 6)->chance, (1 - 6 * 0.0333) * 0.1167),
          "one-handed and lower-level crafts cost their share");
    // The owner's screenshot of a Priceless wand's Max Mana (2026-12-25): T1 1.00%, T2 3.25%; seven affixes could come.
    check(near(job("Basic", 100, false, 1, 7)->chance, 0.01) && std::abs(job("Basic", 100, false, 2, 7)->chance - 0.0325) < 0.0001,
          "a wand's Max Mana comes as often as the game says");
    // And its Ultimate prefixes (three screenshots, same day): T1 5.00%, T2 13.12%; five could come.
    check(near(job("Ultimate", 100, false, 1, 5)->chance, 0.05) && std::abs(job("Ultimate", 100, false, 2, 5)->chance - 0.1312) < 0.0001,
          "and so do its Ultimate affixes");
    // Its Intelligence (Advanced, same day): T1 1.00%, T2 3.22%; eight could come.
    check(near(job("Advanced", 100, false, 1, 8)->chance, 0.01) && std::abs(job("Advanced", 100, false, 2, 8)->chance - 0.0322) < 0.0001,
          "and its Intelligence, an Advanced one");
    check(!job("Ultimate", 86, false) && !job("Basic", 82, false) && feText(1437.0) == "~1,400 FE" && feText(38.2) == "~38 FE" && feText(1.5) == "~1.5 FE",
          "what cannot be crafted has no cost, and costs show two figures");
    prices.fe.erase(200030);
    check(!prices.complete() && !job("Ultimate", 100, false), "a missing ember price gives no cost");
}

// The rules (owner, 2026-12-25): every set given keeps them in the build it makes, and a stronger change is used with one that
// makes up for what it takes. `part`: only the rules that need changes to make up for each other.
void checkRules(const Selftest& self, const char* file, Search& search, bool part) {
    auto& [tabs, page] = search;
    const auto defences = [&](const nlohmann::json& b) { return tob::buildDefences(self.game, b); };
    const tob::Defences was = defences(tabs.build);
    const auto lowest = [](const tob::Defences& d) {   // of the elemental ones, below (-) or above their max
        return std::min({d.fire.total - d.fire.max, d.cold.total - d.cold.max, d.lightning.total - d.lightning.max});
    };
    std::printf("    %s: Fire %.0f/%.0f, Cold %.0f/%.0f, Lightning %.0f/%.0f, Erosion %.0f/%.0f, Life %.0f, Mana sealed %.0f%%\n", file, was.fire.total,
                was.fire.max, was.cold.total, was.cold.max, was.lightning.total, was.lightning.max, was.erosion.total, was.erosion.max, was.maxLife,
                was.manaSealNeeded);
    const auto find = [&](const char* name, const UpgradeRules& rules) {
        page.setRules(rules);
        QElapsedTimer clock;
        clock.start();
        page.findUpgrades();
        page.waitForTest();
        std::printf("      %s: %zu sets in %.1f s\n", name, page.sets().size(), static_cast<double>(clock.elapsed()) / 1000.0);
        if (page.sets().empty()) return;
        const auto& s = page.sets()[0];
        std::printf("        %+.1f%% %s\n", (s.set.dps / page.base() - 1.0) * 100.0, qPrintable(s.losses));
        for (qsizetype k = 0; k < s.lines.size(); ++k)
            std::printf("          %s%s\n", qPrintable(s.lines[k]), s.set.forRules[static_cast<std::size_t>(k)] ? "  [for the rules]" : "");
    };
    const auto each = [&](const std::function<bool(const tob::Defences&)>& keeps) {
        bool all = !page.sets().empty();
        for (std::size_t i = 0; i < page.sets().size(); ++i) all = all && keeps(defences(page.withSet(i)));
        return all;
    };
    const auto seals = [&](const tob::Defences& d) { return d.manaSealNeeded <= std::max(100.0, was.manaSealNeeded) + 0.1; };
    find("no rules", {});
    const double free = page.sets().empty() ? 0.0 : page.sets()[0].set.dps;
    check(each(seals), std::string("no set seals more Mana than there is (") + file + ")");
    UpgradeRules rules;
    if (!part) {
        rules.elemental = rules.erosion = UpgradeRules::NotLower;
        find("resistances no lower", rules);
        check(each([&](const tob::Defences& d) {
                  return d.fire.effective > was.fire.effective - 0.1 && d.cold.effective > was.cold.effective - 0.1 &&
                         d.lightning.effective > was.lightning.effective - 0.1 && d.erosion.effective > was.erosion.effective - 0.1;
              }) && page.sets()[0].set.dps <= free * (1 + 1e-9),
              std::string("with resistances no lower, no set lowers one (") + file + ")");
    }
    rules = {};
    rules.elemental = UpgradeRules::Capped;
    rules.life = 0;
    find("elemental at the cap, Life no lower", rules);
    check(page.sets().empty() ? page.status().contains("keeps your rules")
                              : each([&](const tob::Defences& d) { return lowest(d) > -0.1 && d.maxLife > was.maxLife * 0.999; }),
          std::string("with Elemental Resistance at the cap and Life no lower, every set has both (") + file + ")");
    // More than it survives now, so a set has to add it, and never less than asked for.
    rules = {};
    rules.maxHit = static_cast<int>(UpgradeRules::weakest(was).second * 1.2);
    std::printf("      Max hit %.0f (%s) now, at least %d asked for\n", UpgradeRules::weakest(was).second, UpgradeRules::weakest(was).first, rules.maxHit);
    find("a minimum max hit", rules);
    check(each([&](const tob::Defences& d) { return UpgradeRules::weakest(d).second >= rules.maxHit * 0.999; }) &&
              page.sets()[0].set.dps <= free * (1 + 1e-9),
          std::string("with a minimum max hit, every set survives that hit of every type (") + file + ")");
    if (part) return;
    rules = {};
    rules.legendaries = rules.supports = false;
    rules.keepResistanceAffixes = true;
    find("affixes only, resistance ones kept", rules);
    bool only = !page.sets().empty();
    for (const auto& s : page.sets())
        for (int i : s.set.options) {
            const UpgradeChange& c = page.optionsForTest()->changes()[static_cast<std::size_t>(i)];
            only = only && c.kind == UpgradeChange::Kind::Affix && (!c.from.contains("Resistance") || c.from.contains("Penetration"));
        }
    check(only, std::string("only affixes, and none in place of a resistance (") + file + ")");
}

// With all gear kept only supports are left to change; hovering one shows its skill card, with what it replaces.
void checkSupportCard(const Selftest& self) {
    Tabs tabs(self, "youga_myth_test.json");
    UpgradesPage page(self.game, self.data, tabs.supports());
    page.setBuild(&tabs.build);
    page.resize(420, 700);
    page.show();
    QMenu* keep = page.findChild<QToolButton*>("upgradeKeep")->menu();
    QMetaObject::invokeMethod(keep, "aboutToShow");
    for (QAction* a : keep->actions())
        if (!a->text().startsWith("Supports of")) a->trigger();
    UpgradeRules only;
    only.affixes = only.legendaries = false;
    page.setRules(only);
    page.findChild<QSpinBox*>("upgradeMost")->setValue(1);
    page.findUpgrades();
    page.waitForTest();
    bool supports = !page.sets().empty();
    for (const auto& s : page.sets())
        for (int i : s.set.options) supports = supports && page.optionsForTest()->changes()[static_cast<std::size_t>(i)].kind == UpgradeChange::Kind::Support;
    check(supports, "with all gear kept only supports are suggested (youga_myth_test.json)");
    bool shown = false;
    for (QWidget* w : page.findChildren<QWidget*>()) {
        if (shown || !w->property("upgradeChangeIndex").isValid() || !w->isVisible()) continue;
        const QPointF at(2, 2);
        QEnterEvent enter(at, at, w->mapToGlobal(at));
        QApplication::sendEvent(w, &enter);
        shown = SkillCard::instance()->isVisible();
        if (const char* shot = env("TOB_UPGRADES_SUPPORT_SHOT")) SkillCard::instance()->grab().save(shot), page.grab().save(QString(shot) + ".page.png");
    }
    SkillCard::hideNow();
    check(shown, "hovering a support shows its skill card");
}

// The owner's in-game cards (2026-12-25): one of each set of alternative lines, never both.
void checkAlternatives(const Selftest& self) {
    Tabs tabs(self, "Mia_Sage_2.json");
    const UpgradeOptions options(self.data, self.game, tabs.build, {}, kGearOnly);
    const std::vector<std::pair<const char*, std::vector<std::string>>> cards = {
        {"Revered Light", {"+4% Lightning Resistance", "+1 to Beam Skill Level", "+1 additional refraction(s) for the Beam Skill"}},
        {"Imperious Verdict", {"+2 Focus Skill Level", "+150 Max Energy Shield",
                               "When Focus Skills are equipped in the Passive Skill Slot: -60% additional Focus Skill Damage, +80% Focus Buff Effect"}},
        {"Iron and Bloom", {"+1920 Gear Armor", "+8% Minion Attack and Cast Speed", "The damage of Minion Multistrikes increments by an additional 80%",
                            "+1 to the initial Multistrike Count for Spirit Magi", "+10% Elemental Resistance"}},
        {"Mind Infusion", {"+1920 Gear Armor", "+1540 Gear Armor", "1 Minion Skill Level", "+35% Movement Speed for Nearby allies and you",
                           "Triggers Lv. 20 Dark Gate when moving. Cooldown: 6 s", "+30% Armor DMG Mitigation Penetration for Minions"}},
    };
    for (const auto& [name, card] : cards) {
        const nlohmann::json* legendary = nullptr;
        for (const auto& l : self.data.legendaries)
            if (l.value("name", "") == name) legendary = &l;
        if (!legendary) {
            check(false, std::string(name) + " is in the data");
            continue;
        }
        // The pick each group needs for the card's lines.
        nlohmann::json choices = nlohmann::json::array();
        for (const auto& [group, ids] : (*legendary)["pair_ids"].items())
            for (std::size_t o = 0; o < ids.size(); ++o) {
                const QString text = QString::fromStdString((*legendary)["variants"][group][o].get<std::string>());
                const std::string line = RollEditor::resolve(text, RollEditor::newRolls(text)).toStdString();
                if (std::ranges::find(card, line) != card.end())
                    choices.push_back({{"group", group}, {"index", o}, {"corroded", false}, {"values", RollEditor::newRolls(text)}});
            }
        const nlohmann::json item = {{"name", name}, {"craft", {{"kind", "legendary"}, {"corrosion", "none"}, {"legendary", {{"name", name}, {"choices", choices}}}}}};
        std::string slot;
        std::size_t offered = 0;
        bool sized = true;
        for (const UpgradeChange& c : options.changes())
            if (c.title == name) {
                slot = c.slot.starts_with("Ring") ? "Ring" : c.slot;
                ++offered;
                sized = sized && c.lines.size() == card.size();
            }
        CraftDialog dialog(self.data, QString::fromStdString(slot.empty() ? "Helmet" : slot), item);
        const nlohmann::json made = dialog.item()["lines"];
        const bool same = made == nlohmann::json(card);
        if (!same) std::printf("      %s\n", made.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace).c_str());
        std::printf("    %s: offered %zu ways\n", name, offered);
        check(same && sized, std::string(name) + " has the lines of its in-game card");
    }
}

// The owner's in-game card (2026-12-25): one Fire, one Lightning and one Cold line, and a perfect roll takes the fewest points.
void checkRoyalCycle(const Selftest& self) {
    Tabs tabs(self, "Mia_Sage_2.json");
    const UpgradeOptions options(self.data, self.game, tabs.build, {}, kGearOnly);
    std::vector<const UpgradeChange*> found;
    for (const UpgradeChange& c : options.changes())
        if (c.title == "Royal Cycle") found.push_back(&c);
    const std::vector<std::string> want = {
        "+2240 gear Evasion", "+60% Elemental Damage", "+8% Elemental Resistance", "+1% Fire Damage per 10 Strength",
        "+1% Lightning Damage per 10 Dexterity", "+1% Cold Damage per 10 Intelligence",
        "+1% additional Elemental Damage for every 28 of the highest stat among Strength, Dexterity, and Intelligence, up to +40%"};
    check(found.size() == 1 && found[0]->lines == want && found[0]->detail.isEmpty(), "a Royal Cycle has each stat's line once, at its best roll");
    if (found.empty()) return;
    for (const std::string& l : found[0]->lines) std::printf("      %s\n", l.c_str());
    nlohmann::json item = found[0]->entry;
    CraftDialog again(self.data, "Chest", item);
    check(again.item()["lines"] == item["lines"], "and the Crafter makes it so");
    // One saved with tlidb's nine lines opens with the six.
    nlohmann::json old = item;
    old["craft"]["legendary"].erase("choices");
    old["craft"]["legendary"]["lines"] = nlohmann::json::array();
    for (int i = 0; i < 9; ++i) old["craft"]["legendary"]["lines"].push_back({{"corroded", false}, {"values", nlohmann::json::array()}});
    CraftDialog opened(self.data, "Chest", old);
    check(opened.item()["lines"].size() == item["lines"].size(), "one saved with the doubled lines opens with each once");
}

// A Vorax limb's grafts take affix places too (issue #80): on a chest with two affixes and a graft on each side every affix
// replaces one; without its suffix graft, one suffix place is free.
void checkGrafts(const Selftest& self) {
    const nlohmann::json none = nlohmann::json::array();
    const auto affix = [](long long family, const char* tier, nlohmann::json values) {
        return nlohmann::json{{"family", family}, {"tier", tier}, {"upgrade", 0}, {"values", std::move(values)}};
    };
    const auto graft = [&](const char* text, const char* side) {
        return nlohmann::json{{"text", text}, {"side", side}, {"at", 2}, {"corroded", false}, {"values", none}};
    };
    nlohmann::json chest = {{"slot", "Chest"}, {"name", "Vorax Limb: Chest"}};
    chest["craft"] = {{"kind", "vorax"}, {"type", "Vorax Limb: Chest"}, {"base", ""}, {"ilvl", 86}, {"corrosion", "none"}, {"base_affixes", none}};
    chest["craft"]["prefixes"] = {affix(2511413, "0", {89}), affix(2511458, "0", none)};
    chest["craft"]["suffixes"] = {affix(2521408, "1", {17}), affix(2521453, "0", {60})};
    const nlohmann::json first = graft("Wield My Sword", "prefix"), second = graft("Absolve My Sin", "suffix");
    const auto emptyPlaces = [&](const nlohmann::json& grafts) {
        nlohmann::json item = chest;
        item["craft"]["organ"] = {{"legendary", "Silent Avowal"}, {"lines", grafts}};
        item = CraftDialog(self.data, "Chest", item).item();
        const nlohmann::json build = {{"items", nlohmann::json::array({item})}};
        const UpgradeOptions options(self.data, self.game, build, {}, kGearOnly);
        std::set<std::string> empty;
        int replacing = 0;
        for (const UpgradeChange& c : options.changes())
            if (c.kind == UpgradeChange::Kind::Affix) {
                if (c.from.isEmpty()) empty.insert(c.side + std::to_string(c.at));
                else ++replacing;
            }
        return std::pair{empty, replacing};
    };
    const auto [full, replacing] = emptyPlaces(nlohmann::json::array({first, second}));
    check(full.empty() && replacing > 20, "a limb full of affixes and grafts only has affixes replaced");
    check(emptyPlaces(nlohmann::json::array({first})).first == std::set<std::string>{"suffix2"}, "without one graft, its place is free");
}

// A legendary whose base asks for more than the build's level is left out (Farewell Desire is on a level 64 sword).
void checkRequiredLevel(const Selftest& self) {
    const nlohmann::json sword = {{"slot", "Main Hand"}, {"name", "Sword"}, {"lines", nlohmann::json::array()},
                                  {"craft", {{"kind", "crafted"}, {"type", "One-Handed Sword"}, {"base", "Battlefield Longsword"}}}};
    const auto offered = [&](const CraftData& data, int level) {
        nlohmann::json build = {{"items", nlohmann::json::array({sword})}};
        if (level > 0) build["character_level"] = level;
        const UpgradeOptions options(data, self.game, build, {}, kGearOnly);
        return std::ranges::any_of(options.changes(), [](const UpgradeChange& c) {
            return c.kind == UpgradeChange::Kind::Legendary && c.entry.value("name", "") == "Farewell Desire";
        });
    };
    check(!offered(self.data, 51), "a level 51 character is not offered a level 64 sword");
    check(offered(self.data, 64) && offered(self.data, 0), "a level 64 character is, and so is a build without a level (100)");
    CraftData unknown = self.data;
    for (auto& [id, legendary] : unknown.itemIds["legendaries"].items())
        if (legendary.value("name", "") == "Farewell Desire") legendary["base"] = nullptr;
    check(offered(unknown, 51), "a legendary whose required level is not known is still offered");
}

// An empty support socket the board would open is offered, within the build's Energy.
void checkEmptySockets(const Selftest& self) {
    Tabs tabs(self, "Mia_Sage_2.json");
    const auto offered = [&](nlohmann::json build) {
        tabs.skills.setBuild(&build);   // the editor says what each socket takes
        const UpgradeOptions options(self.data, self.game, build, tabs.supports(), kGearOnly);
        std::pair<std::size_t, std::size_t> n{0, 0};   // offered for an empty socket, and of those the ones that can go in
        for (std::size_t i = 0; i < options.changes().size(); ++i)
            if (const UpgradeChange& c = options.changes()[i]; c.kind == UpgradeChange::Kind::Support && c.from.isEmpty()) {
                ++n.first;
                n.second += options.with({static_cast<int>(i)}).has_value();
            }
        tabs.skills.setBuild(&tabs.build);
        return n;
    };
    check(offered(tabs.build).second > 0, "an empty support socket is offered supports (Mia_Sage_2.json)");
    // One support in the main skill's first socket: the second costs 10 Energy. A fifth socket on another skill spends it all.
    nlohmann::json one = tabs.build;
    for (auto& skill : one["skills"]["active"])
        if (skill.is_object() && skill.value("name", "") == one["skills"].value("main", "")) skill["supports"] = {{{"name", "Haunt"}}};
    nlohmann::json spent = one;
    const nlohmann::json full = {{"name", "Precise: Cruelty"}, {"supports", {nullptr, nullptr, nullptr, nullptr, {{"name", "Haunt"}}}}};
    spent["skills"]["passive"] = {full, full, full, full};
    const auto free = offered(one), none = offered(spent);
    std::printf("    sockets: %zu of %zu can go in; with the Energy spent %zu of %zu\n", free.second, free.first, none.second, none.first);
    check(none.second < free.second, "a socket the Energy cannot open is left alone");
}

} // namespace

// Areas of their own, side by side in tools\check.ps1 -Full: upgrades searches (every core), the two
// upgradeitems make Crafter windows (one core each).
void selftestUpgrades(const Selftest& self) {
    std::cout << "upgrades\n";
    if (const char* file = env("TOB_UPGRADES_RULES")) {   // dev: another build under the rules
        Search search(self, file);
        return checkRules(self, file, search, false);
    }
    if (const char* file = env("TOB_UPGRADES_BUILD")) {   // dev: another build's sets and time
        Search search(self, file);
        return checkFind(self, file, search);
    }
    checkCosts();
    checkRoyalCycle(self);
    checkRequiredLevel(self);
    checkGrafts(self);
    checkAlternatives(self);
    checkEmptySockets(self);
    Search mia(self, "Mia_Sage_2.json");
    checkFind(self, "Mia_Sage_2.json", mia);
    // TOB_UPGRADES_PART (tools\check.ps1 -Full, when the upgrade code did not change; owner, 2026-12-26): one build's searches.
    const bool part = env("TOB_UPGRADES_PART") != nullptr;
    checkRules(self, "Mia_Sage_2.json", mia, part);
    checkStop(self);
    if (!part) {
        Search myth(self, "youga_myth_test.json");
        checkRules(self, "youga_myth_test.json", myth, false);
    }
    checkSupportCard(self);
    checkTables(self);
}

void selftestUpgradeItems(const Selftest& self) {
    std::cout << "upgradeitems\n";
    checkItems(self, "Mia_Sage_2.json", true, -1);   // True Flame Immolation without supports: its empty sockets take some
    checkItems(self, "youga_myth_test.json", true, 0);
}

void selftestUpgradeItems2(const Selftest& self) {
    std::cout << "upgradeitems2\n";
    checkItems(self, "youga_myth_test.json", true, 1);
}
