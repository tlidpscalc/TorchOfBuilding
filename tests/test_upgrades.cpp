#include "tob/Upgrades.h"
#include "tob/GameData.h"
#include "tob/Build.h"
#include "tob/SkillDps.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>

using namespace tob;
using Catch::Approx;

namespace {

const GameData& gameData() {
    static const GameData data = GameData::load(TOB_DATA_DIR);
    return data;
}

nlohmann::json myth() {
    std::ifstream in(std::string(TOB_DATA_DIR) + "/builds/youga_myth_test.json");
    return nlohmann::json::parse(in);
}

} // namespace

TEST_CASE("Stat weights: an additional damage line is its own multiplier") {
    const auto weights = statWeights(gameData(), myth(), {"+5% additional damage", "+10% Max Life"});
    REQUIRE(weights.size() == 2);
    CHECK(weights[0].line == "+5% additional damage");
    CHECK(weights[0].used);
    CHECK(weights[0].gain == Approx(0.05).epsilon(1e-6));
    CHECK(weights[1].used);   // Max Life is modelled (Defence.cpp), but this build has no line scaling with it
    CHECK(weights[1].gain == Approx(0.0).margin(1e-12));
}

TEST_CASE("Stat weights: every default line is understood by the parser") {
    for (const auto& w : statWeights(gameData(), myth(), defaultUpgradeLines())) {
        INFO(w.line);
        CHECK(w.used);
        CHECK(w.gain >= -1e-9);
    }
}

// buildDps against the full calculation, for every build: ctest "DPS pinned: <build>" (tob_coverage --check-dps), one
// process per build so they run in parallel.

// The same remove-one-piece comparisons as the Myth friend's dummy runs (tests/test_build.cpp).
TEST_CASE("Contributions match removing each part by hand") {
    const nlohmann::json build = myth();
    const double base = buildDps(gameData(), build);
    const auto parts = contributions(gameData(), build);
    auto find = [&](const std::string& group, const std::string& name) -> const Contribution* {
        for (const Contribution& c : parts)
            if (c.group == group && c.name == name) return &c;
        return nullptr;
    };
    const Contribution* witch = find("Pactspirit", "Witch of the Night");
    REQUIRE(witch);
    CHECK(witch->worth == Approx(base / 3.921e12).epsilon(0.005));
    const Contribution* magus = find("Skill", "Summon Thunder Magus");
    REQUIRE(magus);
    CHECK(magus->dpsWithout < base);
    const Contribution* follower = find("Follower", "Witch Rat");
    REQUIRE(follower);
    CHECK(follower->worth == Approx(3.158).epsilon(0.005));
    // The main skill is never removed; its supports are weighed, except trait-granted ones.
    CHECK_FALSE(find("Skill", "Homing Frost Bolt"));
    CHECK(find("Support", "Multiple Projectiles"));
    CHECK_FALSE(find("Support", "Clockwork Core"));
    // Most valuable first.
    for (std::size_t i = 1; i < parts.size(); ++i)
        if (parts[i - 1].worth > 0.0 && parts[i].worth > 0.0) CHECK(parts[i - 1].worth >= parts[i].worth);
}

// The Skills tab saves an emptied support slot, and an empty skill slot, as null (alpha feedback, 2026-11-01:
// "cannot use value() with null").
TEST_CASE("Contributions skip empty support and skill slots") {
    nlohmann::json build = myth();
    nlohmann::json* main = nullptr;
    for (auto& s : build["skills"]["active"])
        if (s.value("name", "") == build["skills"].value("main", "")) main = &s;
    REQUIRE(main);
    auto& supports = (*main)["supports"];
    std::size_t emptied = 0;
    while (emptied < supports.size() && supports[emptied].value("trait", false)) ++emptied;
    REQUIRE(emptied + 1 < supports.size());
    const std::string gone = supports[emptied].value("name", ""), kept = supports.back().value("name", "");
    supports[emptied] = nullptr;
    build["skills"]["active"].push_back(nullptr);
    build["skills"]["passive"].push_back(nullptr);
    std::vector<Contribution> parts;
    REQUIRE_NOTHROW(parts = contributions(gameData(), build));
    auto has = [&](const std::string& group, const std::string& name) {
        return std::ranges::any_of(parts, [&](const Contribution& c) { return c.group == group && c.name == name; });
    };
    CHECK_FALSE(has("Support", gone));
    CHECK(has("Support", kept));
    CHECK_FALSE(has("Support", "support"));
    CHECK_FALSE(has("Skill", "skill"));
}

TEST_CASE("Support fit is read from the support card's text") {
    const nlohmann::json& skills = gameData().skills;
    CHECK(supportFits(skills, "Homing Frost Bolt", "Multiple Projectiles") == SupportFit::Fits);
    std::string why;
    CHECK(supportFits(skills, "Homing Frost Bolt", "Mass Effect", &why) == SupportFit::DoesNotFit);
    CHECK(why == "it supports Empower Skills");
    CHECK(supportFits(skills, "Aim", "Mass Effect") == SupportFit::Fits);
    CHECK(supportFits(skills, "Aim", "Well-Fought Battle") == SupportFit::Fits);
    CHECK(supportFits(skills, "Biting Cold", "Preparation") == SupportFit::Fits);
    CHECK(supportFits(skills, "Summon Thunder Magus", "Preparation") == SupportFit::DoesNotFit);   // a passive skill
    CHECK(supportFits(skills, "Biting Cold", "Deepened Curse") == SupportFit::Fits);
    CHECK(supportFits(skills, "Summon Thunder Magus", "Precise: Superpower") == SupportFit::Fits);
    CHECK(supportFits(skills, "Homing Frost Bolt", "Focused Shot: Aspire (Magnificent)", &why) == SupportFit::DoesNotFit);
    CHECK(why == "it only supports Focused Shot");
    // A summon's supports act on its minion's skills: Target Projection works on Thunder Magus (confirmed in game).
    CHECK(supportFits(skills, "Summon Thunder Magus", "Target Projection") != SupportFit::DoesNotFit);
}

// The rules in support_rules.json (tli-dps-calc's tables) decide before the card's text (owner, 2026-12-03).
TEST_CASE("Support fit follows support_rules.json") {
    const nlohmann::json& skills = gameData().skills;
    REQUIRE(skills["Ailment Termination"].contains("support_rule"));
    REQUIRE(skills["Homing Frost Bolt"].contains("game_tags"));
    // "Supports skills that hit enemies": the text cannot say, the rule can.
    CHECK(supportFits(skills, "Homing Frost Bolt", "Ailment Termination") == SupportFit::Fits);
    CHECK(supportFits(skills, "Aim", "Ailment Termination") == SupportFit::DoesNotFit);
    // Stricter than the text: Control Spell's "Supports Spell Skills" needs a spell that hits or deals damage over time,
    // and Spell Tangle leaves Channeled skills out.
    std::string why;
    CHECK(supportFits(skills, "Biting Cold", "Control Spell", &why) == SupportFit::DoesNotFit);
    CHECK(why == "the game does not allow it on Biting Cold");
    CHECK(supportFits(skills, "Homing Frost Bolt", "Control Spell") == SupportFit::Fits);
    CHECK(supportFits(skills, "Thundercloud", "Spell Tangle") == SupportFit::DoesNotFit);
    // Looser than the text: Elemental Impact ("Supports Attack Skills") takes any skill that hits.
    CHECK(supportFits(skills, "Homing Frost Bolt", "Elemental Impact") == SupportFit::Fits);
    // The text's reason stays when both say no.
    CHECK(supportFits(skills, "Homing Frost Bolt", "Mass Effect", &why) == SupportFit::DoesNotFit);
    CHECK(why == "it supports Empower Skills");
    // A summon: the rule reads its minions' skills too (Blind on a Module, used in Mia's Sage setup), and a passive summon still
    // takes no Preparation.
    CHECK(supportFits(skills, "Module: Ratlin Stormer Captain", "Blind") != SupportFit::DoesNotFit);
    CHECK(supportFits(skills, "Summon Thunder Magus", "Preparation") == SupportFit::DoesNotFit);
}

// The Summon tag alone leaves nothing to the text: an Aura or Empower Skill that summons nothing has no Minions for a support to act
// on (reported 2026-12-30: Radical Order was offered Periodic Burst, Deepened Curse and ~150 more).
TEST_CASE("A Summon-tagged skill without Minions takes only the supports its rule allows") {
    const nlohmann::json& skills = gameData().skills;
    for (const char* aura : {"Radical Order", "Precise: Radical Order"}) {
        INFO(aura);
        for (const char* wrong : {"Periodic Burst", "Deepened Curse", "Added Cold Damage", "Maniacal Army", "Preparation"})
            CHECK(supportFits(skills, aura, wrong) == SupportFit::DoesNotFit);
        for (const char* right : {"Aura Amplification", "Seal Conversion", "Increased Area"})
            CHECK(supportFits(skills, aura, right) == SupportFit::Fits);
    }
    for (const char* empower : {"Dark Gate", "Machine Army"}) {
        INFO(empower);
        CHECK(supportFits(skills, empower, "Deepened Curse") == SupportFit::DoesNotFit);
        CHECK(supportFits(skills, empower, "Mass Effect") == SupportFit::Fits);
        CHECK(supportFits(skills, empower, "Extended Duration") == SupportFit::Fits);
    }
}

TEST_CASE("An Activation Medium goes on no Passive Skill") {
    const nlohmann::json& skills = gameData().skills;
    std::string why;
    for (const char* passive : {"Cruelty", "Radical Order", "Summon Thunder Magus"})
        for (const char* medium : {"Activation Medium: Rhythm", "Activation Medium: Critical Strike", "Activation Medium: Elite"}) {
            INFO(medium << " on " << passive);
            CHECK(supportFits(skills, passive, medium, &why) == SupportFit::DoesNotFit);
        }
    CHECK(why == "it only goes on Active Skills");
    CHECK(supportFits(skills, "Biting Cold", "Activation Medium: Elite") != SupportFit::DoesNotFit);
    // The Magi's own supports, whose cards also say "each Active Skill".
    CHECK(supportFits(skills, "Summon Thunder Magus", "Summon Thunder Magus: Continuation (Magnificent)") == SupportFit::Fits);
}

// The game's support shop for Summon Thunder Magus, whole (owner's screenshots, 2026-12-30). It does not show the "Precise" versions or
// the skill's own Noble and Magnificent supports.
TEST_CASE("Summon Thunder Magus takes exactly the supports the game offers it") {
    const std::set<std::string> shop = {
        "Empowered Element", "Thrive in Adversity", "Resurgence", "Weakness Infiltration", "Reckless Aggression", "Seize",
        "Swiftstep Spell", "Empowered Insight", "Windbolt", "Target Projection", "Sluggish", "Exhaustion", "Vigor Restitution",
        "Mana Convergence", "Phantom Trace", "Blessed Leap", "Dual Onslaught", "Vigilant Guard", "Honed Edge", "Rising Evil",
        "Frostbloom", "Elemental Conversion", "Tangle Surge", "Willpower", "Protection Field", "Friend of Spirit Magi",
        "Added Physical Damage", "Harvest Time", "Savage Growth", "Psychic Burst", "Mass Effect", "Well-Fought Battle",
        "Elemental Duo", "Servant Life", "Servant Damage", "Cooldown Reduction", "Seal Conversion", "Enhanced Ailment",
        "Ailment Termination", "Electric Punishment", "Blind", "Pain Amplification", "Wind Projectiles", "Attack Focus",
        "Restrain", "Fire Explosion", "Elemental Impact", "Hunting Tempo", "Cataclysm", "Projectile Penetration", "Grudge",
        "Slow Projectile", "Recklessness", "Elemental Fusion", "Control Spell", "Added Lightning Damage", "Added Cold Damage",
        "Added Fire Damage", "Shortened Duration", "Jump", "Cost Conversion", "Quick Decision", "Passivation",
        "Electric Overload", "Improved Corrosion", "Deep Wounds", "Lightning to Cold", "Physical to Fire",
        "Critical Strike Damage Increase", "Critical Strike Rating Increase", "Added Erosion Damage", "Extended Duration",
        "High Voltage", "Additional Ignite", "Glacial Freeze", "Tendonslicer", "Overload", "Multistrike",
        "Multiple Projectiles"};
    const nlohmann::json& skills = gameData().skills;
    for (const auto& [name, card] : skills.items()) {
        const auto tags = card.value("tags", nlohmann::json::array());
        if (std::ranges::find(tags, "Support") == tags.end() || name.starts_with("Precise") || name.ends_with(")")) continue;
        INFO(name);
        CHECK(supportFits(skills, "Summon Thunder Magus", name) == (shop.contains(name) ? SupportFit::Fits : SupportFit::DoesNotFit));
    }
}

TEST_CASE("A summon's supports go by its own Minions' skills") {
    const nlohmann::json& skills = gameData().skills;
    // No Magus or troop curses, and only some use Projectiles, Melee or Area Skills.
    for (const char* summon : {"Summon Fire Magus", "Summon Frost Magus", "Summon Rock Magus", "Summon Erosion Magus", "Summon Machine Guard",
                               "Module: Trog Mage"}) {
        INFO(summon);
        for (const char* wrong : {"Deepened Curse", "Periodic Burst", "Aura Amplification", "Multiple Projectiles"})
            CHECK(supportFits(skills, summon, wrong) == SupportFit::DoesNotFit);
        CHECK(supportFits(skills, summon, "Increased Area") == SupportFit::Fits);
    }
    CHECK(supportFits(skills, "Summon Spider Tank", "Multiple Projectiles") == SupportFit::Fits);
    CHECK(supportFits(skills, "Summon Rock Magus", "Steamroll") == SupportFit::Fits);
    CHECK(supportFits(skills, "Summon Fire Magus", "Steamroll") == SupportFit::DoesNotFit);
}

// Every support in the test builds was set up in game, so none may be refused.
TEST_CASE("No support in the Youga builds is refused") {
    for (const char* file : {"youga_ultimate_one", "youga_myth_test", "youga_lewis_test", "Mia_Sage_2"}) {
        std::ifstream in(std::string(TOB_DATA_DIR) + "/builds/" + file + ".json");
        const nlohmann::json build = nlohmann::json::parse(in);
        for (const char* kind : {"active", "passive"})
            for (const auto& skill : build["skills"].value(kind, nlohmann::json::array()))
                for (const auto& sup : skill.value("supports", nlohmann::json::array())) {
                    if (!sup.is_object()) continue;
                    std::string why;
                    const std::string s = skill.value("name", ""), p = sup.value("name", "");
                    INFO(file << ": " << p << " on " << s);
                    CHECK(supportFits(gameData().skills, s, p, &why) != SupportFit::DoesNotFit);
                }
    }
}

// A support its skill cannot take is greyed out in game: it stays in its slot, costs the slot's Energy and does nothing
// (owner, 2027-01-01).
TEST_CASE("A greyed out support does nothing but cost its slot's Energy") {
    const nlohmann::json& skills = gameData().skills;
    const auto fits = [&](const char* skill, std::vector<const char*> names) {
        nlohmann::json list = nlohmann::json::array();
        for (const char* n : names) list.push_back(n ? nlohmann::json{{"name", n}} : nlohmann::json());
        return fittingSupports(skills, skill, list);
    };
    CHECK(fits("Hammer of Ash", {"Added Fire Damage", "Control Spell", nullptr}) == std::vector<bool>{true, false, true});
    // Whirling Blade gives Whirlwind the Projectile tag; greyed out on another skill it gives none.
    CHECK(fits("Whirlwind", {"Wind Projectiles", nullptr, nullptr, nullptr, "Whirlwind: Whirling Blade (Noble)"}) == std::vector<bool>(5, true));
    CHECK(fits("Thunder Spike", {"Wind Projectiles", nullptr, nullptr, nullptr, "Whirlwind: Whirling Blade (Noble)"}) ==
          std::vector<bool>{false, true, true, true, false});

    nlohmann::json build = myth();
    nlohmann::json& list = build["skills"]["active"][0]["supports"];
    REQUIRE(list.size() == 5);
    nlohmann::json empty = build;
    empty["skills"]["active"][0]["supports"][4] = nullptr;
    list[4] = {{"name", "Multistrike"}};   // on a Spell
    const double dps = buildDps(gameData(), build);
    CHECK(dps > 0.0);
    CHECK(dps == Approx(buildDps(gameData(), empty)).epsilon(1e-12));
    const BuildState with = loadBuild(gameData(), build), without = loadBuild(gameData(), empty);
    CHECK(with.config.var("energy spent").value_or(0) == Approx(without.config.var("energy spent").value_or(0) + 100.0));
    CHECK(std::ranges::any_of(with.lines, [](const LineReport& l) { return l.source == "Support: Multistrike" && l.error.starts_with("inactive"); }));
}

// A skill card's "Limited to ..." against the weapons held (owner's screenshot, 2027-01-01: with a hammer Spiral Strike is greyed
// out and Hammer of Ash is not).
TEST_CASE("Which weapons a skill works with") {
    const nlohmann::json& skills = gameData().skills;
    const auto fits = [&](const char* skill, std::vector<std::string> held) { return weaponFits(skills[skill], held); };
    CHECK(fits("Spiral Strike", {"One-Handed Hammer"}) == false);
    CHECK(fits("Hammer of Ash", {"One-Handed Hammer"}) == true);
    CHECK(fits("Spiral Strike", {"Claw", "STR Shield"}) == true);
    CHECK(fits("Spiral Strike", {"Two-Handed Sword"}) == false);
    // Of two weapons both must be right, in either hand (owner, 2027-01-01).
    CHECK(fits("Thunder Spike", {"Wand", "One-Handed Sword"}) == false);
    CHECK(fits("Thunder Spike", {"One-Handed Sword", "Wand"}) == false);
    CHECK(fits("Thunder Spike", {"One-Handed Axe", "One-Handed Sword"}) == false);
    CHECK(fits("Thunder Spike", {"Claw", "One-Handed Sword"}) == true);
    CHECK(fits("Gale Slash", {"One-Handed Axe", "One-Handed Sword"}) == true);
    CHECK(fits("Double Thrusts", {"Dagger", "Wand"}) == false);
    CHECK(fits("Double Thrusts", {"Dagger", "One-Handed Sword"}) == true);
    CHECK(fits("Double Thrusts", {"Dagger", "DEX Shield"}) == false);
    CHECK(fits("Ice Shot", {"Musket"}) == true);
    CHECK(fits("Ice Shot", {"Wand"}) == false);
    CHECK(fits("Chain Lightning", {"Wand"}) == true);   // no restriction
    CHECK(!fits("Spiral Strike", {}).has_value());      // no weapon yet: not judged
    CHECK(!fits("Spiral Strike", {""}).has_value());    // nor one of no known type
    // Every card's wording is read: a weapon that matches nothing is refused (Moon's Dawn's "Staffs" are not known).
    for (const auto& [name, card] : skills.items())
        if (card.contains("restriction") && name != "Moon's Dawn") {
            INFO(name << ": " << card["restriction"].get<std::string>());
            CHECK(weaponFits(card, {"Nothing"}) == false);
        }
}

// A skill the weapon cannot use is not cast by hand: 0 DPS as the main skill and in Full DPS, unless something triggers it
// (owner, 2027-01-01, with a clip: Activation Medium: Track casts Thunder Spike with a hammer held).
TEST_CASE("A skill the weapon cannot use is cast only by triggers") {
    std::ifstream in(std::string(TOB_DATA_DIR) + "/builds/Girth_Rosa.json");
    nlohmann::json build = nlohmann::json::parse(in);   // Timid, with Thunder Spike (slot 2) and Berserking Blade ticked
    const auto hold = [&](const char* type) {
        for (nlohmann::json& item : build["items"])
            if (item.value("slot", "") == "Main Hand") item["type"] = type;
    };
    const auto part = [](const FullDpsResult& r, const std::string& skill) {
        for (const FullDpsPart& p : r.parts)
            if (p.skill == skill) return p;
        FAIL("no part " << skill);
        return FullDpsPart{};
    };
    hold("Two-Handed Axe");   // Berserking Blade takes axes, Thunder Spike does not
    const FullDpsResult full = calculateFullDps(gameData(), build);
    CHECK(part(full, "Thunder Spike").dps == 0.0);
    CHECK(part(full, "Thunder Spike").result.wrongWeapon);
    CHECK(part(full, "Berserking Blade").dps > 0.0);
    CHECK_FALSE(part(full, "Berserking Blade").result.wrongWeapon);
    const BuildState with = loadBuild(gameData(), build);
    CHECK(std::ranges::any_of(with.lines, [](const LineReport& l) { return l.source == "Skill: Thunder Spike" && l.error.find("weapon") != std::string::npos; }));

    build["skills"]["main"] = "Thunder Spike";
    nlohmann::json& slot = build["skills"]["active"][1];
    const auto dps = [&] { return calculateMainSkillDps(loadBuild(gameData(), build)); };
    CHECK(dps().wrongWeapon);
    CHECK(dps().dps == 0.0);
    CHECK(dps().castsPerSecond == 0.0);
    // On a Medium that triggers it: as with a weapon that could, its Hand Cast box off.
    for (const char* medium : {"Activation Medium: Track", "Activation Medium: Rhythm"}) {
        INFO(medium);
        slot["supports"][0] = {{"name", medium}};
        const double triggered = dps().dps;
        CHECK(triggered > 0.0);
        slot["hand_cast"] = false;
        CHECK(dps().dps == Approx(triggered).epsilon(1e-12));
        slot.erase("hand_cast");
    }
    // Still Attack has you attack yourself.
    slot["supports"] = {{{"name", "Activation Medium: Still Attack"}}, nullptr, nullptr, nullptr, nullptr};
    CHECK(dps().dps == 0.0);
    const auto energy = [&] { return loadBuild(gameData(), build).config.var("energy spent"); };
    const auto spent = energy();   // the Medium's slot costs the same
    hold("One-Handed Sword");
    CHECK(energy() == spent);
    CHECK(dps().dps > 0.0);
}
