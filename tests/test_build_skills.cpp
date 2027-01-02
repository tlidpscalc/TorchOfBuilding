// Build tests: skill mechanics (spells, channels, projectiles, sentries, Terra, Tangles, Spell Burst and Ripple, triggers, Mobility and Focus skills, Energy).
#include "build_fixtures.h"

#include "tob/AreaMap.h"
#include "tob/Constants.h"
#include "tob/Defence.h"
#include "tob/Dummy.h"
#include "tob/Upgrades.h"
#include <cmath>
#include <optional>
#include <regex>

using namespace tob;
using namespace buildtest;
using Catch::Approx;

// GameData::skill's index (2026-11-11, for the hover what-ifs) finds what the card-by-card scan finds: every card by its
// name and by a loose spelling of it, the first card in the map's order where two names are the same loosely. A copy,
// or skills that gained a card, are scanned, and find their own cards.
TEST_CASE("Skill cards are found by name through the index as by the scan") {
    const GameData& data = gameData();
    REQUIRE(data.skillIndexOf != nullptr);
    auto scan = [](const GameData& d, const std::string& name) -> const nlohmann::json* {
        for (auto it = d.skills.begin(); it != d.skills.end(); ++it)
            if (looseKey(it.key()) == looseKey(name)) return &it.value();
        return nullptr;
    };
    for (auto it = data.skills.begin(); it != data.skills.end(); ++it) {
        INFO(it.key());
        CHECK(data.skill(it.key()) == scan(data, it.key()));
        CHECK(data.skill("  " + it.key() + "!") == scan(data, it.key()));
    }
    CHECK(data.skill("Precise Spell Amplification") == data.skill("Precise: Spell Amplification"));
    CHECK(data.skill("No Such Skill Anywhere") == nullptr);
    GameData copy = data;
    const nlohmann::json* own = copy.skill("Biting Cold");
    REQUIRE(own);
    CHECK(own != data.skill("Biting Cold"));
    CHECK(own == &copy.skills["Biting Cold"]);
    copy.skills["Zz Test Card"] = {{"name", "Zz Test Card"}};
    CHECK(copy.skill("zz test card") == &copy.skills["Zz Test Card"]);
}

// True Flame Immolation cannot be cast as a Tangle (owner, 2026-11-08): Spell Tangle adds only its "+27.9% additional
// damage" (Lv. 20 with Mia's level bonuses), so her Acquaintance's Dormant Entanglement has no inactivated Tangle to
// count (it read 7.02T, x1.40 more, when the skill was tangled).
TEST_CASE("Spell Tangle on True Flame Immolation adds only its additional damage") {
    std::ifstream in(std::string(TOB_DATA_DIR) + "/builds/Mia_Sage_2.json");
    nlohmann::json build = nlohmann::json::parse(in);
    build["skills"]["active"][0]["supports"][0] = {{"name", "Spell Tangle"}, {"level", 20}};
    const BuildState b = loadBuild(gameData(), build);
    CHECK_FALSE(b.main.spellTangle);
    CHECK_FALSE((b.main.tags & bit(SkillTag::Tangle)) != 0);
    const SkillDpsResult r = calculateMainSkillDps(b);
    CHECK(r.tangles == Approx(1.0));
    CHECK(r.dps == Approx(3.920e12 * 1.279).epsilon(0.005));
}

// Its "-20% additional ... Sealed Mana Compensation" changes nothing here: the boots' aura seals no Mana.
// Electric Overload's card has its buff on two lines ("gains a buff on Critical Strike. The buff lasts 2 s." and "Buffs
// grant +10% additional Lightning Damage to this skill"): read as one buff on Critical Strike for 2 s.
TEST_CASE("Electric Overload: its buff on Critical Strike, written over two card lines, is read") {
    GameData data = attackData();
    data.skills["Test Overload"] = {{"name", "Test Overload"},
                                    {"tags", {"Support", "Lightning"}},
                                    {"levels",
                                     {{{"level", 1},
                                       {"text",
                                        {"Supports skills that deal damage.", "The supported skill gains a buff on Critical Strike. The buff lasts 2 s.",
                                         "Buffs grant +10% additional Lightning Damage to this skill"}}}}}};
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["active"][0]["supports"] = {{{"name", "Test Overload"}, {"level", 1}}};
    const BuildState state = loadBuild(data, build);
    int read = 0;
    for (const LineReport& l : state.lines)
        if (l.source.find("Test Overload") != std::string::npos) {
            CHECK(l.ok);
            read += l.line.find("Lightning Damage") != std::string::npos;
        }
    CHECK(read == 1);
}

TEST_CASE("The Spell Amp Sequence scales a Precise Spell Amplification") {
    std::ifstream in(std::string(TOB_DATA_DIR) + "/builds/Mia_Sage_2.json");
    nlohmann::json build = nlohmann::json::parse(in);
    const double plain = calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    for (auto& item : build["items"]) {
        if (item["slot"] != "Off Hand") continue;
        item["lines"].push_back("+120% Spell Amplification Aura");
        item["lines"].push_back("-20% additional Spell Amplification Sealed Mana Compensation");
    }
    const BuildState b = loadBuild(gameData(), build);
    for (const LineReport& l : b.lines)
        if (l.source.starts_with("Gear: Off Hand")) CHECK(l.ok);
    CHECK(calculateMainSkillDps(b).dps == Approx(plain * 2.02 / 1.54).epsilon(0.002));
}

TEST_CASE("Channelling: held stacks at max, Beams spend them and start again from 1 + Min") {
    auto channel = [](const std::string& skill, std::initializer_list<const char*> lines,
                      const nlohmann::json& vars = nlohmann::json::object()) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"][0]["name"] = skill;
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        if (!vars.empty()) build["config"]["vars"] = vars;
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    auto bolt = [&](std::initializer_list<const char*> lines) { return channel("Test Bolt", lines); };
    const double base = bolt({}).hitDps;

    // Kept stacks sit at max (5): +50%.
    CHECK(channel("Test Channel", {}).hitDps == Approx(base * 1.5));
    // +2 Max: 7 stacks, and the per-additional-max line counts the 2.
    CHECK(channel("Test Channel", {"+2 Max Channeled Stacks"}).hitDps == Approx(base * 1.7));
    CHECK(channel("Test Channel", {"+2 Max Channeled Stacks",
                                   "+10% additional damage for every +1 additional Max Channeled Stack(s)"}).hitDps ==
          Approx(base * 1.7 * 1.2));
    // Min does nothing for kept stacks.
    CHECK(channel("Test Channel", {"+2 to the Min Channeled Stacks"}).hitDps == Approx(base * 1.5));
    // Config sets the current stacks.
    CHECK(channel("Test Channel", {}, {{"channeled stacks", 2}}).hitDps == Approx(base * 1.2));
    // Time spent channelling is unlimited on the dummy.
    CHECK(channel("Test Channel", {"+9% additional damage for every 1 s spent channeling, up to 3 time(s)"}).hitDps ==
          Approx(base * 1.5 * 1.27));

    // "While channeling" holds with a channelled skill and no other (issue #43, Windbreath Dispersion); the Config can
    // switch it off.
    const char* doubled = "+50% chance to deal Double Damage while channeling";
    CHECK(channel("Test Channel", {doubled}).hitDps == Approx(base * 1.5 * 1.5));
    CHECK(channel("Test Beam", {doubled}).hitDps == Approx(base * 1.3 * 1.5));
    CHECK(bolt({doubled}).hitDps == Approx(base));
    {
        auto state = [](const std::string& skill, const char* slot, const char* line, bool off = false) {
            nlohmann::json build = attackBuild(false, false);
            build["skills"]["main"] = skill;
            build["skills"]["active"][0]["name"] = skill;
            build["items"].push_back({{"slot", slot}, {"name", "Test Ring"}, {"lines", {line}}});
            if (off) build["config"]["flags_off"] = {"channeling"};
            return loadBuild(attackData(), build);
        };
        const char* right = "+50% chance to deal Double Damage while channeling when equipped in the right Ring slot";
        CHECK(calculateMainSkillDps(state("Test Channel", "Ring 2", right)).hitDps == Approx(base * 1.5 * 1.5));
        CHECK(calculateMainSkillDps(state("Test Channel", "Ring 1", right)).hitDps == Approx(base * 1.5));
        CHECK(calculateMainSkillDps(state("Test Channel", "Ring 2", right, true)).hitDps == Approx(base * 1.5));
        // The defences read it too.
        const char* taken = "-20% additional damage taken while channeling";
        const double plain = calculateMainSkillDps(state("Test Channel", "Ring 1", "+1 Strength")).defences.physicalEhp.taken;
        CHECK(calculateMainSkillDps(state("Test Channel", "Ring 1", taken)).defences.physicalEhp.taken == Approx(plain * 0.8));
        CHECK(calculateMainSkillDps(state("Test Bolt", "Ring 1", taken)).defences.physicalEhp.taken == Approx(plain));
    }

    // A Beam rises from 1 to 5 and spends them: 3 on average. +2 Min: rounds start at 3, so 4 on average.
    CHECK(channel("Test Beam", {}).hitDps == Approx(base * 1.3));
    CHECK(channel("Test Beam", {"+2 to the Min Channeled Stacks"}).hitDps == Approx(base * 1.4));
    // Spells hitting at their own rate (2 casts/s here; base is one 100-damage hit per cast).
    const double perHit = base / 2.0;
    CHECK(channel("Thundercloud", {}).hitDps == Approx(perHit * 5.0));                              // 1 hit/s per stack
    CHECK(channel("Thundercloud", {"+6 Max Channeled Stacks"}).hitDps == Approx(perHit * 9.0));     // max at 9
    CHECK(channel("Thundercloud", {"+100% Cast Speed"}).hitDps == Approx(perHit * 5.0));            // not cast speed
    // Heavy Cloud (owner's clip, 2027-01-01: 15 hits/s at 5 stacks): all 3 clouds strike the dummy.
    const char* heavy = "The supported skill generates 2 additional Thunderclouds, but -66% additional duration";
    CHECK(channel("Thundercloud", {heavy}).hitDps == Approx(perHit * 15.0));
    CHECK(channel("Ring of Blades", {}).hitDps == Approx(perHit * 5.0));                            // 5 blades, 1 hit/s each
    CHECK(channel("Ring of Blades", {}, {{"ring of blades hits per blade", 2.0}}).hitDps == Approx(perHit * 10.0));
    // A turn of the ring (owner's clips, 2027-01-01, 60 fps): 77.9 frames at +108% Skill Area, 69.05 with +20% Projectile Speed too.
    CHECK(channel("Ring of Blades", {"+108% Skill Area"}).hitDps == Approx(perHit * 5.0 * 60.0 / 77.9).epsilon(0.002));
    CHECK(channel("Ring of Blades", {"+108% Skill Area", "+20% Projectile Speed"}).hitDps == Approx(perHit * 5.0 * 60.0 / 69.05).epsilon(0.008));
    // However fast they turn, a blade hits at most every 0.25 s (card; owner, 2027-01-01).
    CHECK(channel("Ring of Blades", {"+1000% Projectile Speed"}).hitDps == Approx(perHit * 5.0 * 4.0));
    // Strength in Numbers (owner's clips, 2027-01-01): a Minion's ring of 3 blades hits as yours do; of 1, 2 and 3 Guards out, 0, 1 and 2 rings hit.
    const char* numbers = "When the supported skill generates a Projectile, it generates additional Projectiles for up to 6 Minions, but "
                          "each Minion can only have up to 3 Projectiles";
    CHECK(channel("Ring of Blades", {numbers}).hitDps == Approx(perHit * 5.0));   // no Minions
    CHECK(channel("Ring of Blades", {numbers}, {{"minions with blades hitting", 1}}).hitDps == Approx(perHit * 8.0));
    CHECK(channel("Ring of Blades", {numbers}, {{"minions with blades hitting", 9}}).hitDps == Approx(perHit * 23.0));   // 6 at most
    CHECK(channel("Ring of Blades", {numbers}, {{"minions with blades hitting", 1}, {"channeled stacks", 2}}).hitDps == Approx(perHit * 4.0));
    for (const double out : {1.0, 2.0, 3.0, 9.0})
        CHECK(channel("Ring of Blades", {numbers}, {{"synthetic troops in map", out}}).hitDps == Approx(perHit * (5.0 + 3.0 * std::min(out - 1.0, 6.0))));
    // Blade Formation (owner, 2026-12-06): every blade out at once, 5 + 1 per +1 Projectile Quantity, up to +7.
    const char* atOnce = "When casting the supported skill, creates all Projectiles at once";
    const char* perQuantity = "+1 Max Projectiles for the supported skill for every +1 Projectile Quantity, up to +7";
    CHECK(channel("Ring of Blades", {atOnce}, {{"channeled stacks", 2}}).hitDps == Approx(perHit * 5.0));
    CHECK(channel("Ring of Blades", {atOnce, perQuantity, "+3 Projectile Quantity"}).hitDps == Approx(perHit * 8.0));
    CHECK(channel("Ring of Blades", {atOnce, perQuantity, "+10 Projectile Quantity"}).hitDps == Approx(perHit * 12.0));
    CHECK(channel("Howling Gale", {}).hitDps == Approx(perHit * 1.5));
    CHECK(channel("Howling Gale", {"+100% Cast Speed"}).hitDps == Approx(perHit * 3.0));
    // Beams: the beam every round, the at-max part once per 5 rounds; Icebound's Icy Blades are 2 projectiles, the
    // second at 35%.
    CHECK(channel("Scorching Beam", {}).hitDps == Approx(perHit * (2.0 + 2.0 / 5.0 * 3.0)));
    CHECK(channel("Icebound Beam", {}).hitDps == Approx(perHit * (2.0 + 2.0 / 5.0 * 3.0 * 1.35)));
    // Immolate (owner's test, 2026-12-05): the beam keeps its stacks at max and still explodes every 3 rounds (Scorching
    // Beam: the explosion is 3x the beam hit); a Beam with a per-stack bonus holds all 5 (x1.5, not the 1.3 average).
    const char* immolate = "No explosions will be generated at max channeled stacks. Instead, the skill generates 1 explosion "
                           "for every 3 channeled stack(s) it gains. The explosions generated by this skill cause Self-Destruct";
    CHECK(channel("Scorching Beam", {immolate}).hitDps == Approx(perHit * (2.0 + 2.0 / 3.0 * 3.0)));
    CHECK(channel("Test Beam", {immolate}).hitDps == Approx(base * 1.5));
    // Its explosions' crits count as Critical Strikes dealt recently (owner, 2026-12-05): 2 casts and 2/3 explosions a
    // second, 4 s, at the crit chance.
    {
        const SkillDpsResult r = channel("Scorching Beam", {immolate, "+500% Critical Strike Rating", "Adds 50 - 50 Base Trauma Damage",
                                                            "+100% chance to inflict Trauma",
                                                            "+10% additional Trauma Damage (multiplies) for each Critical Strike dealt recently. Stacks up to 4 time(s)"});
        const SkillDpsResult plain = channel("Scorching Beam", {immolate, "+500% Critical Strike Rating", "Adds 50 - 50 Base Trauma Damage",
                                                                "+100% chance to inflict Trauma"});
        REQUIRE(r.atMaxPartHitsPerSecond == Approx(2.0 / 3.0));
        const double mean = (2.0 + 2.0 / 3.0) * r.critChance * 4.0;   // more than the beam's crits alone; random, capped at 4
        double factor = 0.0, seen = 0.0, term = std::exp(-mean);
        for (int k = 0; k < 4; ++k) { factor += term * std::pow(1.1, k); seen += term; term *= mean / (k + 1); }
        factor += (1.0 - seen) * std::pow(1.1, 4);
        CHECK(ailmentDps(r, "trauma") == Approx(ailmentDps(plain, "trauma") * factor));
    }

    // Min caps at Max - 1 and the rest is excess (owner): +5 Min with Max 5 is 1 excess, and a Beam is at max every round.
    const char* perExcess = "+26% additional Channeled Skill Damage for every 1 excess stack of Min Channeled Stacks";
    const char* atLeast2 = "+50% additional Channeled Skill Damage when there are at least 2 excess stack(s) of Min Channeled Stacks";
    CHECK(channel("Test Channel", {"+5 to the Min Channeled Stacks", perExcess, atLeast2}).hitDps ==
          Approx(base * 1.5 * 1.26));
    CHECK(channel("Test Channel", {"+6 to the Min Channeled Stacks", perExcess, atLeast2}).hitDps ==
          Approx(base * 1.5 * 1.52 * 1.5));
    CHECK(channel("Test Channel", {"+4 to the Min Channeled Stacks", perExcess}).hitDps == Approx(base * 1.5));
    CHECK(channel("Test Beam", {"+5 to the Min Channeled Stacks"}).hitDps == Approx(base * 1.5));
    // Min caps at Max - 1: +4 Min already starts a Beam at max, so it is at max (and spends) every round.
    CHECK(channel("Test Beam", {"+4 to the Min Channeled Stacks"}).hitDps == Approx(base * 1.5));

    // Whirlwind spends its stacks too, though it is not a Beam (owner): every round sweeps (100%), but the round at
    // max (one in 5) has the 20% chance of a 400% Steep Strike in the sweep's place (owner's clips, 2027-01-01: one number,
    // twice a sweep's); its stacks average 3 (+30%).
    const double strike = channel("Test Strike", {}).hitDps;   // 200% weapon damage, same attack speed
    CHECK(channel("Whirlwind", {}).hitDps == Approx(strike / 2.0 * (0.96 + 0.04 * 4.0) * 1.3));
    CHECK(channel("Whirlwind", {"+4 to the Min Channeled Stacks"}).hitDps ==
          Approx(strike / 2.0 * (0.8 + 0.2 * 4.0) * 1.5));

    // Endless Wind: the Steep Strike is one Wind Blade, for the same damage.
    const char* endless = "Steep Strikes of the supported skill release Wind Blades at enemies within 20m instead of dealing damage to enemies around you";
    CHECK(channel("Whirlwind", {endless}).hitDps == Approx(strike / 2.0 * (0.96 + 0.04 * 4.0) * 1.3));

    // Beam reaps once per trip to max: 2 rounds/s over 5 rounds, or 3 rounds with +2 Min.
    const double wilt = 20 * 3 * 0.7;
    const char* reap = "Reaps enemies within the Beam Area, dealing 0.5s of Damage Over Time.";
    CHECK(channel("Test Beam", {"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance", reap}).reapingDps ==
          Approx(0.5 * wilt * 1.3 * 0.4));
    CHECK(channel("Test Beam", {"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance", reap,
                                "+2 to the Min Channeled Stacks"}).reapingDps == Approx(0.5 * wilt * 1.4 * 2.0 / 3.0));
    CHECK(channel("Test Channel", {"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance", reap}).reapingDps == 0.0);
    // +4 Min: at max every round, so a reap every cast.
    CHECK(channel("Test Beam", {"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance", reap,
                                "+4 to the Min Channeled Stacks"}).reapingDps == Approx(0.5 * wilt * 1.5 * 2.0));
}

TEST_CASE("Projectiles: +1 per Projectile Quantity; all hit the dummy only with a Shotgun Effect") {
    auto run = [](const std::string& skill, std::initializer_list<const char*> lines,
                  const nlohmann::json& vars = nlohmann::json::object()) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"][0]["name"] = skill;
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        if (!vars.empty()) build["config"]["vars"] = vars;
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    // Without a Shotgun Effect only one of the 3 projectiles hits the dummy.
    const double arrow = run("Test Arrow", {}).hitDps;
    CHECK(run("Test Arrow", {"+2 Projectile Quantity"}).hitDps == Approx(arrow));
    CHECK(run("Test Arrow", {"+2 Projectile Quantity"}).projectiles == 1.0);
    // With one (70% falloff) all 3 hit, later ones at 30%; Config caps how many land.
    CHECK(run("Test Volley", {"+2 Projectile Quantity"}).hitDps == Approx(arrow * 1.6));
    CHECK(run("Test Volley", {"+2 Projectile Quantity"}, {{"projectiles hitting the dummy", 2}}).hitDps == Approx(arrow * 1.3));
    // A support can grant the Shotgun Effect.
    CHECK(run("Test Arrow", {"+2 Projectile Quantity", "The supported skill has Shotgun Effect. The Shotgun Effect falloff "
                                                      "coefficient is 70%, but it has a shorter range"}).hitDps ==
          Approx(arrow * 1.6));
    // The falloff applies to ailment damage too (in-game tooltip), which matters for Wilt's independent stacks: three
    // projectiles apply three stacks, worth 1.6 / 3 each. Ignite keeps its strongest, full-damage instance (owner).
    const char* wilt[] = {"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance"};
    CHECK(ailmentDps(run("Test Volley", {wilt[0], wilt[1], "+2 Projectile Quantity"}), "wilt") ==
          Approx(ailmentDps(run("Test Volley", {wilt[0], wilt[1]}), "wilt") * 1.6));
    const char* ignite[] = {"Adds 10 - 30 Base Ignite Damage", "+100% Ignite chance"};
    CHECK(ailmentDps(run("Test Volley", {ignite[0], ignite[1], "+2 Projectile Quantity"}), "ignite") ==
          Approx(ailmentDps(run("Test Volley", {ignite[0], ignite[1]}), "ignite")));
    // A support without a number: later hits at 36% (in-game tooltip); "-20% base damage coefficient for subsequent
    // effects" multiplies it (owner's reading): 36% x 0.8.
    CHECK(run("Test Arrow", {"+2 Projectile Quantity", "The supported skill has Shotgun Effect"}).hitDps ==
          Approx(arrow * (1.0 + 2.0 * 0.36)));
    CHECK(run("Test Arrow", {"+2 Projectile Quantity", "The supported skill has Shotgun Effect",
                             "-20% base damage coefficient for subsequent effects of Shotgun Effect for the supported skill"})
              .hitDps == Approx(arrow * (1.0 + 2.0 * 0.288)));
    // Issue #8 (Corrosive Throw): a card whose projectiles cannot hit the same enemy has no Shotgun Effect of its own,
    // whatever its falloff; one granted by a support uses the support's falloff.
    CHECK(run("Test Throw", {"+2 Projectile Quantity"}).projectiles == 1.0);
    CHECK(run("Test Throw", {"+2 Projectile Quantity"}).hitDps == Approx(arrow));
    CHECK(run("Test Throw", {"+2 Projectile Quantity", "The supported skill has Shotgun Effect. The Shotgun Effect falloff "
                                                      "coefficient is 70%, but it has a shorter range"}).hitDps ==
          Approx(arrow * 1.6));
    // A Shotgun Effect granted with no number (Split Shot: Volley, owner 2026-12-04) takes the card's own falloff: 87%,
    // later hits at 13% (the plain arrow, whose card has none, keeps the tooltip's 36% above).
    CHECK(run("Test Throw", {"+2 Projectile Quantity", "The supported skill has Shotgun Effect"}).projectiles == 3.0);
    CHECK(run("Test Throw", {"+2 Projectile Quantity", "The supported skill has Shotgun Effect"}).hitDps ==
          Approx(arrow * (1.0 + 2.0 * 0.13)));
    // Blitz Strike (owner, 2026-12-03): Shotgun Effect 2 s of every 3, at the card's 87% falloff: 1 + 2 x 0.13 x 2/3.
    constexpr const char* kBlitz = "Every 3 s, the next time the supported skill is cast, Blinks forward by up to 8 m or to "
                                   "the highest rarity enemy within 8 m, then gains a buff that lasts for 2 s";
    constexpr const char* kBlitzShotgun = "While the buff is active, the supported skill has Shotgun Effect";
    CHECK(run("Test Throw", {"+2 Projectile Quantity", kBlitz, kBlitzShotgun}).hitDps ==
          Approx(arrow * (1.0 + 2.0 * 0.13 * 2.0 / 3.0)));
    CHECK(run("Test Throw", {"+2 Projectile Quantity", kBlitz}).hitDps == Approx(arrow));
    // Corrosive Throw's card (owner's clips, 2026-12-03): one more projectile per Multistrike Count, up to 3. At 100%
    // a chain is counts 0, 1: with a 70% Shotgun Effect 3 projectiles (1 + 2 x 0.3 = 1.6 hits), then 4 (1.9).
    constexpr const char* kCard = "Every time this skill Multistrikes, gains 1 stack of buff. +1 Projectile Quantity for each "
                                  "stack of the buff, up to 3 , which is reset when Multistrike ends. The increased "
                                  "Projectile Quantity is affected by the Multistrike Count of the current skill";
    constexpr const char* kShotgun70 = "The supported skill has Shotgun Effect. The Shotgun Effect falloff coefficient is 70%, "
                                       "but it has a shorter range";
    const double chain = run("Test Throw", {"+2 Projectile Quantity", kShotgun70, "+100% Multistrike Chance"}).hitDps;
    CHECK(run("Test Throw", {"+2 Projectile Quantity", kShotgun70, "+100% Multistrike Chance", kCard}).hitDps ==
          Approx(chain * (1.6 + 1.9) / 3.2));
    // Preemptive Strike's +1 initial count: both attacks at count 1, 4 projectiles each.
    CHECK(run("Test Throw", {"+2 Projectile Quantity", kShotgun70, "+100% Multistrike Chance", kCard, "+1 initial Multistrike Count"})
              .hitDps == Approx(run("Test Throw", {"+2 Projectile Quantity", kShotgun70, "+100% Multistrike Chance",
                                                   "+1 initial Multistrike Count"}).hitDps * 1.9 / 1.6));
    // Without a Shotgun Effect one projectile lands whatever the count.
    CHECK(run("Test Throw", {"+2 Projectile Quantity", "+100% Multistrike Chance", kCard}).hitDps ==
          Approx(run("Test Throw", {"+2 Projectile Quantity", "+100% Multistrike Chance"}).hitDps));
    // Swift Strike (owner): +6% additional damage and +10% additional Attack Speed per stack, the stacks the attack's
    // Multistrike Count (ASSUMED). At 100% the extra attack (count 1) takes both; every attack plays in 1/1.2 of an attack
    // outside Multistrike (owner, 2026-12-03).
    const double plainChain = run("Test Throw", {"+100% Multistrike Chance"}).hitDps;
    CHECK(run("Test Throw", {"+100% Multistrike Chance", "Buffs gained from Multistrikes of the supported skill also +6% "
                                                         "additional damage for the supported skill"}).hitDps ==
          Approx(plainChain * 2.06 / 2.0));
    CHECK(run("Test Throw", {"+100% Multistrike Chance", "Buffs gained from Multistrikes of the supported skill also +10% "
                                                         "additional Attack Speed for the supported skill"}).hitDps ==
          Approx(plainChain * 2.0 / (1.0 + 1.0 / 1.1)));
    // Corrosive Throw: Augmentation (owner, 2026-12-04): "+3 buff stack upper limit" raises the card buff's cap of 3 to
    // 6, Swift Strike's stacks with it. At 400% a chain is 5 attacks, counts 0 to 4: stacks 0, 1, 2, 3, 3 at the cap of
    // 3 (+54% over the chain), 0 to 4 with the limit raised (+60%).
    constexpr const char* kSwift6 = "Buffs gained from Multistrikes of the supported skill also +6% additional damage for the supported skill";
    const double capped = run("Test Throw", {"+400% Multistrike Chance", kSwift6}).hitDps;
    CHECK(run("Test Throw", {"+400% Multistrike Chance", kSwift6, "+3 buff stack upper limit for the supported skill"}).hitDps ==
          Approx(capped * 5.60 / 5.54));
    // A fixed count from the card ignores Projectile Quantity: 2 projectiles, the second at 50%.
    CHECK(run("Test Spikes", {}).hitDps == Approx(arrow * 1.5));
    CHECK(run("Test Spikes", {"+2 Projectile Quantity"}).hitDps == Approx(arrow * 1.5));
}

TEST_CASE("Released channels and Demolisher Charge") {
    auto run = [](const std::string& skill, std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"][0]["name"] = skill;
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const double per100 = run("Test Strike", {}).hitDps / 2.0;   // 1.8 attacks/s, Test Strike deals 200%
    // A cycle is 5 rounds + the release: 6 attacks, 3.33 s at 1.8/s. A charge restores in 3 s, counted only while the
    // skill has none: consumed at a channel's start every cycle.
    // Savage Charge: 5 Charges (100%) and a Savage Strike (600%, x1.9 with the charge) per 6 attacks.
    CHECK(run("Savage Charge", {}).hitDps == Approx(per100 * (5.0 * 1.0 + 6.0 * 1.9) / 6.0));
    // +100% Restoration Speed: still one charge per cycle.
    CHECK(run("Savage Charge", {"+100% Demolisher Charge Restoration Speed"}).hitDps ==
          Approx(per100 * (5.0 + 6.0 * 1.9) / 6.0));
    // +100% Attack Speed: cycles of 1.67 s; a charge used at a start is back by the release but kept for the next
    // start (owner), so every other cycle.
    const SkillDpsResult fast = run("Savage Charge", {"+100% Attack Speed"});
    CHECK(fast.hitDps == Approx(per100 * 2.0 * (5.0 + 6.0 * 1.45) / 6.0));
    // Charged Pummel: nothing while channelling; the Pummel (400%) gets +70% per stack (x4.5 at 5) with a charge, and
    // the charge brings an Electric Field: 30% every 1/3 s (owner's clip) for 2 s + 0.2 s per stack = 9 ticks.
    CHECK(run("Charged Pummel", {}).hitDps == Approx(per100 * (4.0 * 4.5 + 0.3 * 9.0) / 6.0));
    // Inexhaustible Barrage: 1 + 5 waves of 1 + 5 projectiles (100%) on release.
    CHECK(run("Inexhaustible Barrage", {}).hitDps == Approx(per100 * 36.0 / 6.0));
    CHECK(run("Inexhaustible Barrage", {"+1 to the Min Channeled Stacks"}).hitDps == Approx(per100 * 36.0 / 5.0));
    // Barrage waves (owner, 2026-11-01): "+1 to Barrage Skill Total Waves" at its chance (no more past 100%). The Barrage
    // rule (owner, 2026-12-02, every Barrage skill): "+60% damage increase per wave" makes the Nth wave x(1 + 0.6 (N - 1)),
    // a multiplier of its own, x2.5 on average over 6 waves, whatever the increased damage beside it.
    CHECK(run("Inexhaustible Barrage", {"+125% chance to +1 to Barrage Skill Total Waves when casting a Barrage Skill"}).hitDps ==
          Approx(per100 * 42.0 / 6.0));
    CHECK(run("Inexhaustible Barrage", {"+50% chance to +1 to Barrage Skill Total Waves when casting a Barrage Skill"}).hitDps ==
          Approx(per100 * 39.0 / 6.0));
    CHECK(run("Inexhaustible Barrage", {"Barrage Skills +60% damage increase per wave"}).hitDps ==
          Approx(run("Inexhaustible Barrage", {"+150% additional damage"}).hitDps));
    CHECK(run("Inexhaustible Barrage", {"Barrage Skills +60% damage increase per wave", "+100% damage"}).hitDps ==
          Approx(run("Inexhaustible Barrage", {"+100% damage"}).hitDps * 2.5));
    CHECK(run("Test Strike", {"Barrage Skills +60% damage increase per wave"}).hitDps == Approx(per100 * 2.0));
    // Its waves land on the release, every 6 attacks, one by one on the Dummy (owner, 2026-12-02: every Barrage skill).
    const SkillDpsResult barrage = run("Inexhaustible Barrage", {});
    CHECK(barrage.barrageWaves.fixed == Approx(6.0));
    CHECK(barrage.barrageWaves.releaseEvery == Approx(6.0));
    CHECK(barrage.barrageWaves.gap == Approx(0.8));
    // Other Demolisher skills consume a charge on a cast when they have one: casts 0.556 s apart and a 4 s restore
    // put a charge on every 8th cast.
    CHECK(run("Test Strike", {"This skill gains Demolisher Charge once every 4s.",
                              "+100% additional Hit Damage when the skill consumes Demolisher Charge"}).hitDps ==
          Approx(per100 * 2.0 * (1.0 + 1.0 / 8.0)));
}

TEST_CASE("Spell Burst: full recharge in 2 s, fires on the next cast, casts Max Spell Burst + 1 times") {
    auto burst = [](std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Bolt";
        build["skills"]["active"][0]["name"] = "Test Bolt";
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const SkillDpsResult plain = burst({});
    CHECK(plain.spellBurstsPerSecond == 0.0);

    // A burst casts one time more than its charges, every cast by Spell Burst (owner, 2026-12-08, clip
    // 2026-12-08_1945_burst-activation_two-spell-burst-three-casts: 2 Spell Burst, 3 hits).
    // By hand a burst takes two cast times (owner's clips, 2026-12-08). 2 casts/s, 2 s recharge: a burst every 4 cast
    // times, casting 4 times; one time lost -> 1 normal + 2 burst casts/s.
    const SkillDpsResult three = burst({"+3 Max Spell Burst"});
    CHECK(three.spellBurstsPerSecond == Approx(0.5));
    CHECK(three.spellBurstCasts == 4.0);
    CHECK(three.castsPerSecond == Approx(1.5));
    CHECK(three.castsPerBurst == Approx(3.0));
    CHECK(three.hitDps == Approx(plain.hitDps * 1.5));

    // Recharge 1 s: every burst's two cast times refill it, so every cast bursts.
    CHECK(burst({"+3 Max Spell Burst", "+100% Spell Burst Charge Speed"}).hitDps == Approx(plain.hitDps * 2.0));
    // Recharge 1.33 s is not a whole number of casts: the burst waits for the 3rd cast.
    CHECK(burst({"+3 Max Spell Burst", "+50% Spell Burst Charge Speed"}).spellBurstsPerSecond == Approx(2.0 / 3.0));
    // Casting slower than the recharge bursts on every cast, each burst two cast times: 0.25 bursts/s.
    CHECK(burst({"+3 Max Spell Burst", "-75% Cast Speed"}).hitDps == Approx(plain.hitDps * 0.25 * 4 / 2));

    // Burst-only hit damage scales the burst casts alone, the activating one too: 1 + 2 x 1.5 = 4 of 2 casts.
    CHECK(burst({"+3 Max Spell Burst", "+50% additional Hit Damage for skills cast by Spell Burst"}).hitDps ==
          Approx(plain.hitDps * 4.0 / 2));

    // Burst casts roll ailments too: 3 casts/s x 1.5 s Wilt = 4.5 stacks.
    CHECK(ailmentDps(burst({"+3 Max Spell Burst", "Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance"}), "wilt") ==
          Approx(20 * 4.5 * 0.7));

    // Owner, 2026-10-30. Lucky for casts by Spell Burst once a burst consumes at least 4 charges (the game's Chinese
    // text): with 0-300 added, a roll averages 250, Lucky 300. At +4: 1 normal + 2.5 burst casts a second.
    const char* lucky = "Damage becomes Lucky and at least 4 stack(s) of Spell Burst Charge is consumed when Spell Burst is activated";
    const double four = burst({"+4 Max Spell Burst", "Adds 0 - 300 Cold Damage"}).hitDps;
    CHECK(burst({"+4 Max Spell Burst", "Adds 0 - 300 Cold Damage", lucky}).hitDps == Approx(four * (1.0 + 2.5 * 1.2) / 3.5));
    CHECK(burst({"+3 Max Spell Burst", "Adds 0 - 300 Cold Damage", lucky}).hitDps ==
          Approx(burst({"+3 Max Spell Burst", "Adds 0 - 300 Cold Damage"}).hitDps));
    // Every cast of a burst rolls for charge (owner's clip, 2026-12-26), then each cast after it. A burst's 4 casts, and
    // 0.75 charges a cast time: full at the 2nd cast time (1 charge) unless at most 1 of 4 rolls hits (5/16), at the 3rd
    // (2) unless none of 5 does (1/32): 2 + 5/16 + 1/32 cast times.
    CHECK(burst({"+3 Max Spell Burst", "+50% chance to immediately gain 1 stack(s) of Spell Burst Charge when using a skill. Interval: 0.03s"})
              .spellBurstsPerSecond == Approx(2.0 / (2.0 + 5.0 / 16 + 1.0 / 32)));
    // The clip: 2 Max Spell Burst, a 50% chance of 2 charges, a charge every 54 frames and a cast every 46 (60 a second).
    // A burst misses all 3 rolls 1 time in 8 and then waits one cast more: 2.125 cast times (21 of 24 in the clip).
    const SkillDpsResult clip = burst({"+2 Max Spell Burst", "-34.782609% Cast Speed", "+11.111111% Spell Burst Charge Speed",
                                       "+50% chance to immediately gain 2 stack(s) of Spell Burst Charge when using a skill. Interval: 0.03s"});
    CHECK(clip.spellBurstsPerSecond == Approx(60.0 / 46.0 / 2.125).epsilon(1e-4));
    // Fifth Cosmic Velocity (Youga's Memory Revival): 2 charges a use (its Chinese line says "when using a skill"): a
    // burst's 5 casts refill it whatever the Charge Speed, so every cast bursts, 5 casts at -20%.
    const SkillDpsResult fifth = burst({"+4 Max Spell Burst", "-99% additional Spell Burst Charge Speed",
                                        "100% chance to immediately gain 2 stack(s) of Spell Burst Charge. Interval: 0.03s",
                                        "-20% additional Spell Burst Hit Damage"});
    CHECK(fifth.spellBurstsPerSecond == Approx(1.0));
    CHECK(fifth.hitDps == Approx(plain.hitDps * 5.0 * 0.8 / 2));
    // "For each time it was cast recently" (Forking Thunder: Swift Bolt): the casts of the last 4 s, Spell Burst's
    // included (owner, 2026-11-11): 2 casts/s alone, 1 + 2 with 3 Max Spell Burst.
    const char* recent = "+1% additional damage for each time it was cast recently, up to 20 time(s)";
    CHECK(burst({recent}).hitDps == Approx(plain.hitDps * 1.08));
    CHECK(burst({"+3 Max Spell Burst", recent}).hitDps == Approx(three.hitDps * 1.12));
    CHECK(burst({"+3 Max Spell Burst", "+1% additional damage for each time it was cast recently, up to 8 time(s)"}).hitDps ==
          Approx(three.hitDps * 1.08));
    // Insatiable Greed (Law of Greed, tlidb hover, 2026-11-11): 150% of the increased Attack Speed bonuses join Spell Burst
    // Charge Speed (not the additional ones): +100% -> +150%, a 0.8 s recharge, every 2nd cast bursts.
    const char* greed = "150% of the bonuses to Attack Speed is also applied to Spell Burst Charge Speed";
    CHECK(burst({"+3 Max Spell Burst", greed, "+100% Attack Speed"}).spellBurstsPerSecond == Approx(1.0));
    CHECK(burst({"+3 Max Spell Burst", greed, "+100% additional Attack Speed"}).spellBurstsPerSecond == Approx(0.5));
    REQUIRE(gameData().keystone("Insatiable Greed") != nullptr);   // "Seals 10% Max Mana. Gains Insatiable Greed" names it
    {
        std::ifstream in(std::string(TOB_DATA_DIR) + "/builds/Mia_Sage_2.json");
        nlohmann::json mia = nlohmann::json::parse(in);
        mia["items"].push_back({{"slot", "Ring 2"}, {"name", "Test Ring"}, {"lines", {"Seals 10% Max Mana. Gains Insatiable Greed"}}});
        const BuildState st = loadBuild(gameData(), mia);
        CHECK(std::ranges::any_of(st.mods.mods(), [](const Mod& m) { return m.stat == "AttackSpeedToBurstCharge" && m.value == 150.0; }));
        CHECK(std::ranges::any_of(st.mods.mods(), [](const Mod& m) { return m.stat == "GearSealsMana" && m.value == 10.0; }));
    }
    // Squidnova (Squiddle; owner, 2026-11-11): bursting with at least 4 Max Spell Burst grants it, +16% additional Hit
    // Damage for skills cast by Spell Burst for 10 s, scaled by Squidnova Effect; its "when having Squidnova" lines count.
    // +4: 1 normal + 2.5 burst casts a second; the bursts come every 2 s, so it is always up.
    const char* squid = "Consuming Spell Burst with at least 4 stack(s) of Max Spell Burst grants 1 stack of Squidnova";
    const SkillDpsResult fourBurst = burst({"+4 Max Spell Burst"});
    CHECK(burst({"+4 Max Spell Burst", squid}).hitDps == Approx(fourBurst.hitDps * (1.0 + 2.5 * 1.16) / 3.5));
    CHECK(burst({"+4 Max Spell Burst", squid, "+50% Squidnova Effect"}).hitDps == Approx(fourBurst.hitDps * (1.0 + 2.5 * 1.24) / 3.5));
    CHECK(burst({"+3 Max Spell Burst", squid}).hitDps == Approx(three.hitDps));   // too few to grant it
    CHECK(burst({"+4 Max Spell Burst", squid, "+1 to Max Spell Burst when having Squidnova"}).spellBurstCasts == 6.0);
    CHECK(burst({"+4 Max Spell Burst", "+1 to Max Spell Burst when having Squidnova"}).spellBurstCasts == 5.0);
    // Halves the upper limit (ASSUMED: rounding down): 5 -> 2 charges, 3 casts a burst: 1 + 1.5 casts a second.
    CHECK(burst({"+5 Max Spell Burst", "Halves Spell Burst Upper Limit"}).hitDps == Approx(plain.hitDps * 2.5 / 2));
    // One crit stack per charge consumed, for 10 s, up to 10: 0.5 bursts/s x 3 charges x 10 s = 15 -> 10 (+400%);
    // 1 charge a burst: 5 stacks (+200%). Spells start at 5%.
    const char* crit = "When activating Spell Burst, +40% Spell Critical Strike Rating for every 1 Spell Burst Charge stack "
                       "consumed. Lasts 10s. Stacks up to 10 times";
    CHECK(burst({"+3 Max Spell Burst", crit}).critChance == Approx(0.05 * 5));
    CHECK(burst({"+1 Max Spell Burst", crit}).critChance == Approx(0.05 * 3));
    // "For every stack of Max Spell Burst" and "For every +40% Spell Burst Charge Speed" in front of the bonus.
    CHECK(burst({"+3 Max Spell Burst", "For every stack of Max Spell Burst, +4% additional Spell Damage, up to +16% additional Spell Damage"})
              .hitDps == Approx(three.hitDps * 1.12));

    // tlidb's Chinese manual: skills with a cooldown, triggered skills and Combo skills cannot activate Spell Burst,
    // unless a line lets them.
    auto blocked = [](std::initializer_list<const char*> lines, void (*change)(BuildState&)) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Bolt";
        build["skills"]["active"][0]["name"] = "Test Bolt";
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        BuildState st = loadBuild(attackData(), build);
        change(st);
        return calculateMainSkillDps(st);
    };
    for (auto change : {+[](BuildState& st) { st.main.tags |= bit(SkillTag::Combo); },
                        +[](BuildState& st) { st.main.autoCast = true; },
                        +[](BuildState& st) { st.main.cardCooldown = 4.0; }}) {
        CHECK(blocked({"+3 Max Spell Burst"}, change).spellBurstsPerSecond == 0.0);
        CHECK(blocked({"+3 Max Spell Burst", "The supported skill can activate Spell Burst"}, change).spellBurstsPerSecond > 0.0);
    }
    // Triggered by Activation Medium: Burst Activation, it still bursts; Activation Medium: Spell Burst only triggers
    // the skill when Spell Burst activates (owner).
    // Burst Activation casts only when Spell Burst is full, and every cast bursts: 4 casts per 2 s recharge = 2 burst
    // casts a second against 2 hand casts; Cast Speed does not count, Spell Burst Charge Speed does.
    auto medium = +[](BuildState& st) { st.main.autoCast = st.main.triggerCanBurst = true; };
    const SkillDpsResult triggered = blocked({"+3 Max Spell Burst"}, medium);
    CHECK(triggered.spellBurstsPerSecond == Approx(0.5));
    CHECK(triggered.castsPerSecond == Approx(0.5));
    CHECK(triggered.hitDps == Approx(plain.hitDps * 1.0));
    CHECK(blocked({"+3 Max Spell Burst", "+100% Cast Speed"}, medium).hitDps == Approx(triggered.hitDps));
    CHECK(blocked({"+3 Max Spell Burst", "+100% Spell Burst Charge Speed"}, medium).hitDps == Approx(triggered.hitDps * 2));
    CHECK(blocked({"+3 Max Spell Burst", "+50% additional Hit Damage for skills cast by Spell Burst"}, medium).hitDps ==
          Approx(triggered.hitDps * 1.5));
    // "When using a skill" does nothing for them: the medium triggers the skill, it is not used (owner, 2026-12-26).
    CHECK(blocked({"+3 Max Spell Burst", "+50% chance to immediately gain 1 stack(s) of Spell Burst Charge when using a skill. Interval: 0.03s"},
                  medium).spellBurstsPerSecond == Approx(0.5));
    for (const char* mediumName : {"Activation Medium: Burst Activation", "Activation Medium: Spell Burst"}) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["active"][0]["supports"] = {{{"name", mediumName}}};
        const BuildState st = loadBuild(attackData(), build);
        CHECK(st.main.autoCast);
        CHECK(st.main.triggerCanBurst == (std::string_view(mediumName) == "Activation Medium: Burst Activation"));
    }
}

// "When using a skill" means a cast by hand: a Medium that "triggers the supported skill" gives nothing; one that "uses" it for
// you, or acts "when you use" it, does (owner, 2026-12-26).
TEST_CASE("When using a skill: not on casts an Activation Medium triggers") {
    auto strike = [](const char* medium, std::initializer_list<const char*> lines, bool byHand = true) {
        nlohmann::json build = attackBuild(false, false);
        if (medium) build["skills"]["active"][0]["supports"] = {{{"name", medium}}};
        build["skills"]["active"][0]["hand_cast"] = byHand;
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json(std::vector<std::string>(lines.begin(), lines.end()))}});
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const char* life = "Restores 20 Life when using skills. Interval: 0.2 s";
    const char* mana = "Restores 12 Mana when using skills. Interval: 0.2 s";
    const char* consume = "Consumes 2% of current Life when you use Attack Skills";
    for (const char* medium : {"", "Activation Medium: Still Attack", "Activation Medium: Motionless", "Activation Medium: Root Attack",
                               "Activation Medium: Lock On", "Activation Medium: Resonance Activation"}) {
        INFO(medium);
        const SkillDpsResult r = strike(*medium ? medium : nullptr, {life, mana, consume});
        CHECK(r.usedShare == Approx(1.0));
        CHECK(r.lifeConsumedPerCast == Approx(2.0));
        REQUIRE(r.defences.restores.size() == 1);
        CHECK(r.defences.restores[0].every == Approx(0.2 + 1.0 / r.castsPerSecond));
        CHECK(sheetRow(r, "Potential Mana Restoration per Second"));
    }
    for (const char* medium : {"Activation Medium: Rhythm", "Activation Medium: Instruction", "Activation Medium: Track"}) {
        INFO(medium);
        const SkillDpsResult r = strike(medium, {life, mana, consume});
        CHECK(r.usedShare == 0.0);
        CHECK(r.lifeConsumedPerCast == 0.0);
        REQUIRE(r.defences.restores.size() == 1);
        CHECK(r.defences.restores[0].every == 0.0);
        CHECK_FALSE(sheetRow(r, "Potential Mana Restoration per Second"));
    }
    // "Cast by hand" off: only triggers cast it.
    CHECK(strike(nullptr, {consume}, false).usedShare == 0.0);
}

TEST_CASE("Two Spacetime Illusions: casts at the same moment share Surging Inspiration's interval, which starts on a proc") {
    // Owner, 2026-12-26. Test Bolt twice a second each, 2 Max Spell Burst, a 50% chance of 1 charge, no recharge to speak of. A
    // burst's 3 casts leave 0 charges 1 time in 8 and 1 charge 3 in 8. Then pairs of casts, each with one proc at most: 2 more cast
    // times on average from 1 charge, 14/3 from none. 2 + 14/24 + 6/8 = 10/3 cast times a burst (3.25 if every cast rolled).
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["main"] = "Test Bolt";
    build["skills"]["active"][0]["name"] = "Test Bolt";
    build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                              {"lines", {"+2 Max Spell Burst", "-99% additional Spell Burst Charge Speed", "Own Spacetime Illusion",
                                         "Unable to cast the Main Skill", "+1 Spacetime Illusion upper limit",
                                         "Seals 25% Max Mana. Spacetime Illusion no longer has Cast Frequency limitations",
                                         "+50% chance to immediately gain 1 stack(s) of Spell Burst Charge when using a skill. Interval: 0.03s"}}});
    const SkillDpsResult r = calculateMainSkillDps(loadBuild(attackData(), build));
    CHECK(r.spellBurstsPerSecond == Approx(4.0 / (10.0 / 3.0)).epsilon(1e-6));
}

// Nether King's Divinity (Banishment: Spell Burst) works as Activation Medium: Burst Activation (owner, 2026-12-10).
TEST_CASE("Nether King's Divinity: full Spell Burst triggers the main Spell skill's burst") {
    const char* line = "When Spell Burst is fully charged, triggers the Main Spell Skill on the nearest enemy within 25m and "
                       "attempts to activate the Main Spell Skill's Spell Burst";
    auto run = [&](std::vector<std::string> lines, const char* support = nullptr, bool main = true, bool byHand = true) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Chain Lightning";
        build["skills"]["active"] = {{{"name", "Chain Lightning"}, {"hand_cast", byHand}, {"supports", nlohmann::json::array()}}};
        if (support) build["skills"]["active"][0]["supports"] = {{{"name", support}, {"lines", nlohmann::json::array()}}};
        if (!main) build["skills"]["real_main"] = "Frost Spike";
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    const SkillDpsResult plain = run({});
    // Only its triggers cast it: 4 burst casts every 2 s, whatever the Cast Speed.
    const SkillDpsResult triggered = run({"+3 Max Spell Burst", line});
    CHECK(triggered.spellBurstsPerSecond == Approx(0.5));
    CHECK(triggered.castsPerSecond == Approx(0.5));
    CHECK(triggered.hitDps == Approx(plain.hitDps / plain.castsPerSecond * 2.0));
    CHECK(run({"+3 Max Spell Burst", line, "+100% Cast Speed"}).hitDps == Approx(triggered.hitDps));
    CHECK(run({"+3 Max Spell Burst", line, "+100% Spell Burst Charge Speed"}).hitDps == Approx(triggered.hitDps * 2.0));
    CHECK(run({"+3 Max Spell Burst", line}, nullptr, true, false).hitDps == Approx(triggered.hitDps));   // "Cast by hand" off
    // With the medium too: the same triggers.
    const char* medium = "Activation Medium: Burst Activation";
    CHECK(run({"+3 Max Spell Burst", line}, medium).spellBurstsPerSecond == Approx(run({"+3 Max Spell Burst"}, medium).spellBurstsPerSecond));
    // "Cast by hand" off: the medium still casts it, and nothing does without Spell Burst.
    CHECK(run({"+3 Max Spell Burst"}, medium, true, false).hitDps == Approx(run({"+3 Max Spell Burst"}, medium).hitDps));
    CHECK(run({}, medium, true, false).hitDps == 0.0);
    // No Spell Burst, no trigger; another skill's calculation is not the main skill's.
    CHECK(run({line}).hitDps == Approx(plain.hitDps));
    CHECK(run({"+3 Max Spell Burst", line}, nullptr, false).hitDps == Approx(run({"+3 Max Spell Burst"}).hitDps));
}

// Solid River: as Burst Activation from its Charge Speed on (owner, 2026-12-31).
TEST_CASE("Solid River: full Spell Burst triggers the main skill from its Charge Speed on") {
    const char* line = "When Burst Charge Recovery Speed is at least 240% of the base value, reaching the Max Spell Burst Charge "
                       "triggers the Main Skill on the nearest enemy within 25m and attempts to activate the Main Spell Skill's Spell Burst";
    auto run = [&](std::vector<std::string> lines, const char* support = nullptr, bool byHand = true, const char* skill = "Chain Lightning") {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"] = {{{"name", skill}, {"hand_cast", byHand}, {"supports", nlohmann::json::array()}}};
        if (support) build["skills"]["active"][0]["supports"] = {{{"name", support}, {"lines", nlohmann::json::array()}}};
        lines.push_back("+3 Max Spell Burst");
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    const char* medium = "Activation Medium: Burst Activation";
    const char* below = "+139% Spell Burst Charge Speed";
    const char* reached = "+140% Spell Burst Charge Speed";
    // Below it, nothing changes, with "Cast by hand" off too.
    CHECK(run({line, below}).hitDps == Approx(run({below}).hitDps));
    CHECK(run({line, below}, nullptr, false).hitDps == 0.0);
    // From it on, as Burst Activation, whatever the Cast Speed and the "Cast by hand" box.
    const SkillDpsResult triggered = run({line, reached});
    CHECK(triggered.spellBurstChargeSpeed == Approx(240.0));
    CHECK(triggered.spellBurstsPerSecond == Approx(run({reached}, medium).spellBurstsPerSecond));
    CHECK(triggered.castsPerSecond == Approx(triggered.spellBurstsPerSecond));
    CHECK(triggered.hitDps == Approx(run({reached, "When Spell Burst is fully charged, triggers the Main Spell Skill on the nearest enemy within 25m "
                                                   "and attempts to activate the Main Spell Skill's Spell Burst"}).hitDps));   // the medium has a damage line of its own
    CHECK(run({line, reached, "+100% Cast Speed"}).hitDps == Approx(triggered.hitDps));
    CHECK(run({line, reached}, nullptr, false).hitDps == Approx(triggered.hitDps));
    // Additional Charge Speed counts towards it.
    CHECK(run({line, "+100% Spell Burst Charge Speed", "+20% additional Spell Burst Charge Speed"}, nullptr, false).hitDps > 0.0);
    CHECK(run({line, "+100% Spell Burst Charge Speed", "+19% additional Spell Burst Charge Speed"}, nullptr, false).hitDps == 0.0);
    // An attack is no Spell skill.
    CHECK(run({line, reached}, nullptr, true, "Frost Spike").hitDps == Approx(run({reached}, nullptr, true, "Frost Spike").hitDps));
}

// The other Full DPS skills' casts charge it too (owner, 2026-12-10: Path of Flames).
TEST_CASE("Burst Activation: another Full DPS skill's casts charge Spell Burst") {
    auto run = [](const char* medium, std::vector<std::string> lines, bool path, const char* pathMedium = nullptr) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Chain Lightning";
        nlohmann::json supports = nlohmann::json::array();
        if (medium) supports.push_back({{"name", medium}, {"lines", nlohmann::json::array()}});
        build["skills"]["active"] = {{{"name", "Chain Lightning"}, {"supports", supports}}};
        if (path) build["skills"]["active"].push_back({{"name", "Path of Flames"}, {"full_dps", true}});
        if (path && pathMedium) build["skills"]["active"][1]["supports"] = {{{"name", pathMedium}, {"lines", nlohmann::json::array()}}};
        lines.push_back("+6 Max Spell Burst");
        lines.push_back("+50% chance to immediately gain 1 stack(s) of Spell Burst Charge when using a skill. Interval: 0.03s");
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        return calculateMainSkillDps(loadBuild(gameData(), build)).spellBurstsPerSecond;
    };
    const char* slate = "When Spell Burst is fully charged, triggers the Main Spell Skill on the nearest enemy within 25m and "
                        "attempts to activate the Main Spell Skill's Spell Burst";
    const char* medium = "Activation Medium: Burst Activation";
    // Path of Flames is used 3 times a second: 6 / 2 s + 0.5 x 3 charges a second, in whole frames. The triggered casts
    // roll nothing (owner, 2026-12-26), nor does Path of Flames once a medium triggers it.
    auto frames = [](double charges) { return 30.0 / std::ceil(30.0 * 6.0 / charges - 1e-6); };
    CHECK(run(medium, {}, false) == Approx(frames(3.0)));
    CHECK(run(medium, {}, true) == Approx(frames(4.5)));
    CHECK(run(medium, {}, true, "Activation Medium: Rhythm") == Approx(frames(3.0)));
    CHECK(run(nullptr, {slate}, true) == Approx(run(medium, {}, true)));
}

TEST_CASE("Sentries: every one up, each casting at Cast Frequency, at most 4") {
    // Frost Core (tlidb): one hit every 1 s, base 1 Sentry. Cast Speed only places it.
    auto core = [](std::initializer_list<const char*> lines, nlohmann::json supports = nlohmann::json::array()) {
        nlohmann::json build = nlohmann::json::object();
        build["skills"]["main"] = "Frost Core";
        nlohmann::json skill = nlohmann::json::object();
        skill["name"] = "Frost Core";
        skill["supports"] = supports;
        build["skills"]["active"] = nlohmann::json::array({skill});
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"] = nlohmann::json::array({ring});
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    const SkillDpsResult one = core({});
    CHECK(one.castsPerSecond == Approx(1.0));
    CHECK(core({"Max Sentry Quantity +1"}).castsPerSecond == Approx(2.0));
    CHECK(core({"Max Sentry Quantity +1"}).hitDps == Approx(one.hitDps * 2.0));
    CHECK(core({"Max Sentry Quantity +5"}).castsPerSecond == Approx(4.0));   // the map's cap
    // The Sheet's Max Sentry Quantity (owner, 2026-11-22: the Other tab's Battle section): the card's 1 and the bonus.
    REQUIRE(sheetRow(core({"Max Sentry Quantity +1"}), "Max Sentry Quantity"));
    CHECK(sheetRow(core({"Max Sentry Quantity +1"}), "Max Sentry Quantity")->value == "2");
    CHECK(sheetRow(core({"Max Sentry Quantity +1"}), "Max Sentry Quantity")->group == "Other");
    CHECK_FALSE(sheetRow(one, "Max Sentry Quantity"));
    CHECK(core({"+50% Sentry Skill cast frequency"}).castsPerSecond == Approx(1.5));
    CHECK(core({"+50% additional Sentry Skill Cast Frequency"}).castsPerSecond == Approx(1.5));
    CHECK(core({"+100% Cast Speed"}).castsPerSecond == Approx(1.0));
    // Co-resonance: all of the increased Cast Speed and half of the additional.
    const char* coResonance = "Cast Speed bonus and 50% of additional bonus are also applied to Spell Sentries' Cast Frequency";
    CHECK(core({"+100% Cast Speed", coResonance}).castsPerSecond == Approx(2.0));
    CHECK(core({"+100% additional Cast Speed", coResonance}).castsPerSecond == Approx(1.5));
    // Multifaceted Guard: +1 Sentry up at once (the Chinese: 数量上限) and +20% additional damage.
    const SkillDpsResult guard = core({}, nlohmann::json::array({nlohmann::json{{"name", "Multifaceted Guard"}}}));
    CHECK(guard.castsPerSecond == Approx(2.0));
    CHECK(guard.hitDps == Approx(one.hitDps * 2.0 * 1.2));
    // Sentry Modification: one more placed per cast does nothing once they are all up; +25% additional Cast Frequency.
    CHECK(core({}, nlohmann::json::array({nlohmann::json{{"name", "Sentry Modification"}}})).castsPerSecond == Approx(1.25));
    // "If Sentry Skill has been cast recently" is on by default, "not used in the last 1 s" off (Config, owner).
    CHECK(core({"+30% additional Sentry Damage if Sentry Skill has been cast recently"}).hitDps == Approx(one.hitDps * 1.3));
    CHECK(core({"+10% additional Sentry Damage if Sentry Skill is not used in the last 1 s"}).hitDps == Approx(one.hitDps));
    {
        nlohmann::json build = nlohmann::json::object();
        build["skills"]["main"] = "Frost Core";
        nlohmann::json skill = nlohmann::json::object();
        skill["name"] = "Frost Core";
        build["skills"]["active"] = nlohmann::json::array({skill});
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"},
                               {"lines", {"+30% additional Sentry Damage if Sentry Skill has been cast recently",
                                          "+10% additional Sentry Damage if Sentry Skill is not used in the last 1 s"}}};
        build["items"] = nlohmann::json::array({ring});
        CHECK(calculateMainSkillDps(loadBuild(gameData(), build)).hitDps == Approx(one.hitDps * 1.3));
        // Owner, 2026-12-26: a trigger's casts are not uses, so both count on Rhythm; cast by hand they would not.
        auto both = [&](const char* medium, bool plain) {
            nlohmann::json b = build;
            b["skills"]["active"][0]["supports"] = {{{"name", medium}}};
            if (plain) b["items"][0]["lines"] = nlohmann::json::array();
            return calculateMainSkillDps(loadBuild(gameData(), b)).hitDps;
        };
        CHECK(both("Activation Medium: Rhythm", false) == Approx(both("Activation Medium: Rhythm", true) * 1.3 * 1.1));
        CHECK(both("Activation Medium: Motionless", false) == Approx(both("Activation Medium: Motionless", true) * 1.3));
        // Another Sentry Skill you cast yourself is a use too.
        build["skills"]["active"].push_back({{"name", "Ghost Blade Einherjar"}});
        CHECK(both("Activation Medium: Rhythm", false) == Approx(both("Activation Medium: Rhythm", true) * 1.3));
        build["config"]["flags_off"] = nlohmann::json::array({"sentry skill used in the last second"});
        CHECK(calculateMainSkillDps(loadBuild(gameData(), build)).hitDps == Approx(one.hitDps * 1.3 * 1.1));
        build["skills"]["active"].erase(1);
        build["config"]["flags_off"] = nlohmann::json::array({"sentry skill cast recently"});
        CHECK(calculateMainSkillDps(loadBuild(gameData(), build)).hitDps == Approx(one.hitDps * 1.1));
    }
    // No Spell Burst unless "Sentries can activate Spell Burst".
    CHECK(core({"+3 Max Spell Burst"}).spellBurstsPerSecond == 0.0);
    CHECK(core({"+3 Max Spell Burst", "Sentries can activate Spell Burst"}).spellBurstsPerSecond > 0.0);

    // Attack Sentries (Ghost Blade Einherjar): the weapon's attack speed (1.5 x 1.2 gear = 1.8) is the base, Attack
    // Speed does not count, Cast Frequency does. Its card lets it Multistrike (+100% chance: 2 attacks per chain).
    auto blade = [](std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Ghost Blade Einherjar";
        build["skills"]["active"][0]["name"] = "Ghost Blade Einherjar";
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    const SkillDpsResult ghost = blade({});
    CHECK(ghost.multistrikeAttacks == Approx(2.0));
    // A chain's damage: the blade (93%) on each attack, with its multiplier, and the Explosion (185%) once, on the last
    // attack (owner, 2026-10-30: the max Multistrike Count is wherever the chain ends).
    auto chain = [](double all, double last) { return 93.0 * all + 185.0 * last; };
    CHECK(blade({"+100% Attack Speed"}).hitDps == Approx(ghost.hitDps));
    // 1.8 a second, 2 attacks a chain, the follow-up at +20% speed: 3.6 / (1 + 1 / 1.2); with +50% Cast Frequency
    // 2.7, the follow-up at 1.7 / 1.5 of it: 5.4 / (1 + 1.5 / 1.7).
    CHECK(ghost.castsPerSecond == Approx(3.6 / (1.0 + 1.0 / 1.2)));
    CHECK(blade({"+50% Sentry Skill cast frequency"}).castsPerSecond == Approx(5.4 / (1.0 + 1.5 / 1.7)));
    // Its card: "Multistrikes deal 15% increasing damage for every 1 Sentry(ies) deployed": a chain deals 1 + 1.15 with
    // one Sentry, 1 + 1.30 with two.
    CHECK(blade({"Max Sentry Quantity +1"}).hitDps == Approx(ghost.hitDps * 2.0 * chain(2.30, 1.30) / chain(2.15, 1.15)));
    // "Can only attack again 1 s after launching a Multistrike": a chain sped up to 0.88 s (follow-up at +70%) still
    // waits 1 s, so 2 attacks a second.
    CHECK(blade({"+50% Attack Speed when performing Multistrikes"}).castsPerSecond == Approx(2.0));
    // "+60% additional damage for deployed Sentries when they Multistrike": the extra attack only (tlidb manual).
    CHECK(blade({"+60% additional damage for deployed Sentries when they Multistrike"}).hitDps ==
          Approx(ghost.hitDps * chain(1.0 + 1.15 * 1.6, 1.15 * 1.6) / chain(2.15, 1.15)));
    // The Explosion's share: 185 x 1.15 of the chain.
    const auto explosion = std::find_if(ghost.components.begin(), ghost.components.end(),
                                        [](const auto& c) { return c.name == "explosion"; });
    REQUIRE(explosion != ghost.components.end());
    CHECK(explosion->dps == Approx(ghost.hitDps * 185.0 * 1.15 / chain(2.15, 1.15)));
}

TEST_CASE("Sentries a trigger keeps placing replace the oldest") {
    // Owner, 2026-12-26: at the Max Sentry Quantity a new Sentry replaces the oldest, so on Activation Medium: Rhythm each stands
    // quantity / placed a cast x the interval; cast any other way they are kept up.
    auto with = [](const char* skill, bool attack, std::initializer_list<const char*> lines, double rate) {
        nlohmann::json build = attack ? attackBuild(false, false) : nlohmann::json::object();
        build["skills"]["main"] = skill;
        build["skills"]["active"] = nlohmann::json::array({{{"name", skill}}});
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        if (!build.contains("items")) build["items"] = nlohmann::json::array();
        build["items"].push_back(ring);
        if (rate > 0.0) build["config"]["vars"]["triggered casts per second"] = rate;
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    CHECK(parseModLine("-30% additional Sentry Start Time for the supported skill", "test").mods.at(0).stat == "SentryStartTime");
    constexpr const char *kThree = "Max Sentry Quantity +3", *kTwoACast = "+1 Sentries that can be deployed at a time",
                         *kStart = "-50% additional Sentry Start Time";
    // Frost Core, a hit every 1 s, the first 0.64 s after the Sentry appears (0.32 s of it Start Time). Four Sentries, one every
    // 0.6 s: each stands 2.4 s: hits at 0.64 and 1.64.
    CHECK(with("Frost Core", false, {kThree}, 1.0 / 0.6).castsPerSecond == Approx(2.0 / 0.6));
    // Two a cast every 0.75 s: 1.5 s each, one hit, two Sentries a cast. With half the Start Time hits at 0.48 and 1.48.
    CHECK(with("Frost Core", false, {kThree, kTwoACast}, 1.0 / 0.75).castsPerSecond == Approx(2.0 / 0.75));
    CHECK(with("Frost Core", false, {kThree, kTwoACast, kStart}, 1.0 / 0.75).castsPerSecond == Approx(4.0 / 0.75));
    // Placed every 0.3 s one Sentry goes before it starts.
    CHECK(with("Frost Core", false, {}, 1.0 / 0.3).hitDps == 0.0);
    // A slow trigger: they last the card's 8 s, 0.64 to 7.64 s eight hits, a Sentry every 20 s.
    CHECK(with("Frost Core", false, {}, 0.05).castsPerSecond == Approx(8.0 * 0.05));
    // "+9% Sentry Projectile Speed" (Artisan) is Projectile Speed, which Gale reads (a player's town sheet, 2026-12-26: x5.27 from
    // his talents needs it).
    const ParseResult speed = parseModLine("+9% Sentry Projectile Speed", "test");
    REQUIRE(speed.mods.size() == 1);
    CHECK(speed.mods[0].stat == "ProjectileSpeed");
    CHECK(speed.mods[0].requiredTags == bit(SkillTag::Sentry));
    // Cast by hand they are kept up: neither line matters.
    CHECK(with("Frost Core", false, {kThree, kTwoACast, kStart}, 0.0).castsPerSecond == Approx(4.0));

    // Ghost Blade Einherjar: 1.8 attacks a second, chains of 2 (0.556 s, then 0.463 s; 1.019 s a chain, past the card's 1 s wait).
    // Four Sentries, one every 0.335 s: 1.34 s each, 0.7 s of it attacking: one chain, x(1 + 0.15 x 4) on its second attack.
    constexpr double kOne = 1.0 / 0.335, kCut = 1.0 / 0.235;
    const SkillDpsResult kept = with("Ghost Blade Einherjar", true, {kThree}, 0.0);
    const SkillDpsResult one = with("Ghost Blade Einherjar", true, {kThree}, kOne);
    CHECK(one.castsPerSecond == Approx(kOne * 2.0));
    CHECK(one.multistrikeAttacks == Approx(2.0));
    CHECK(one.hitDps == Approx(kept.hitDps * one.castsPerSecond / kept.castsPerSecond));
    // One every 0.235 s: 0.94 s each, 0.3 s attacking: only the first attack, with no Explosion.
    const SkillDpsResult cut = with("Ghost Blade Einherjar", true, {kThree}, kCut);
    CHECK(cut.castsPerSecond == Approx(kCut));
    CHECK(cut.hitDps == Approx(kept.hitDps * (kCut * 93.0) / (kept.castsPerSecond / 2.0 * (93.0 * 2.6 + 185.0 * 1.6))));
    // Replaced before it starts: nothing.
    CHECK(with("Ghost Blade Einherjar", true, {}, 2.5).hitDps == 0.0);
    // Without Multistrike (Arrow Einherjar): 1.8 a second, 0.7 s: attacks at 0 and 0.556 s.
    CHECK(with("Arrow Einherjar", true, {kThree}, kOne).castsPerSecond == Approx(kOne * 2.0));
}

TEST_CASE("Sentries placed by a trigger attack on their own") {
    // Activation Medium: Rhythm casts the skill that places the Sentries (another player's Ghost Blade clips, 2026-12-26): the
    // Sentries attack and Multistrike at their own Cast Frequency, not once a trigger, cast by hand or not.
    // Three of them, one every 0.3 s: each stands 0.9 s and attacks for 0.26 s of it, once.
    const nlohmann::json three = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"Max Sentry Quantity +2"}}};
    auto with = [&](const char* skill, bool attack, bool byHand, nlohmann::json supports, nlohmann::json vars = nlohmann::json::object()) {
        nlohmann::json build = attack ? attackBuild(false, false) : nlohmann::json::object();
        build["skills"]["main"] = skill;
        build["skills"]["active"] = nlohmann::json::array({{{"name", skill}, {"hand_cast", byHand}, {"supports", std::move(supports)}}});
        if (!build.contains("items")) build["items"] = nlohmann::json::array();
        build["items"].push_back(three);
        if (!vars.empty()) build["config"]["vars"] = std::move(vars);
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    const nlohmann::json rhythm = nlohmann::json::array(
        {{{"name", "Activation Medium: Rhythm"}, {"bonus", "cooldown"}, {"line_tiers", {"1", "2", "1"}}, {"values", {0.3, 15.0}}}});
    for (const auto& [skill, attack] : {std::pair{"Ghost Blade Einherjar", true}, {"Frost Core", false}}) {
        INFO(skill);
        for (bool byHand : {true, false}) {
            const SkillDpsResult r = with(skill, attack, byHand, rhythm);
            CHECK(r.castsPerSecond == Approx(1.0 / 0.3));   // one attack each
            CHECK(r.sentryPlacementsPerSecond == Approx(1.0 / 0.3));
        }
        // A trigger that never fires places none.
        CHECK(with(skill, attack, false, rhythm, {{"triggered casts per second", 0.0}}).dps == 0.0);
    }
    // Nothing places them: not cast by hand and no Activation Medium.
    CHECK(with("Ghost Blade Einherjar", true, false, nlohmann::json::array()).dps == 0.0);
    // Another attack on Rhythm is still used once an interval, with no Multistrike.
    const SkillDpsResult spike = with("Thunder Spike", true, false, rhythm);
    CHECK(spike.castsPerSecond == Approx(1.0 / 0.3));
}

TEST_CASE("Sentry supports: Lone Vanguard, Ghost Blade's Heroes, Arrow Einherjar's Advancement and Arrowstorm") {
    auto with = [](const char* skillName, bool attack, std::initializer_list<const char*> lines) {
        nlohmann::json build = attack ? attackBuild(false, false) : nlohmann::json::object();
        build["skills"]["main"] = skillName;
        nlohmann::json skill = nlohmann::json::object();
        skill["name"] = skillName;
        build["skills"]["active"] = nlohmann::json::array({skill});
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        if (!build.contains("items")) build["items"] = nlohmann::json::array();
        build["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    // Harmonious Field (owner, 2026-10-30): channelled to max (5 stacks) and recast before its 9 s end: Euphoria's +12%
    // additional Sentry damage, x(1 + 5 x 33%) Empower Effect, up all the time; Haze's +30% Empower Skill Effect on top.
    auto field = [](const char* mainSkill, std::initializer_list<const char*> lines) {
        nlohmann::json build = nlohmann::json::object();
        build["skills"]["main"] = mainSkill;
        build["skills"]["active"] = nlohmann::json::array({nlohmann::json{{"name", mainSkill}}, nlohmann::json{{"name", "Harmonious Field"}}});
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"] = nlohmann::json::array({ring});
        return calculateMainSkillDps(loadBuild(gameData(), build)).hitDps;
    };
    const double frost = with("Frost Core", false, {}).hitDps;
    CHECK(field("Frost Core", {}) == Approx(frost * (1.0 + 0.12 * 2.65)));
    CHECK(field("Frost Core", {"+30% Empower Skill Effect for Harmonious Field"}) == Approx(frost * (1.0 + 0.12 * 1.3 * 2.65)));
    CHECK(field("Frost Core", {"+1 Max Channeled Stacks"}) == Approx(frost * (1.0 + 0.12 * 2.98)));
    // Only Sentries take it.
    CHECK(field("Split Firebolt", {}) == Approx(with("Split Firebolt", false, {}).hitDps));

    // Lone Vanguard: one Sentry whatever the Max Sentry Quantity; +75% additional hit damage for each Max Sentry Quantity
    // (the card's 1 and the bonuses), and its distance bonus in full (ASSUMED: the Sentry is placed at the dummy).
    constexpr const char* kOnlyOne = "The supported skill can only deploy 1 Sentry(ies)";
    constexpr const char* kPerQuantity = "For every +1 Max Sentry Quantity, +75% additional Hit Damage for the supported "
                                         "skill (Sentry Skills have +1 Max Sentry Quantity by default)";
    const SkillDpsResult core = with("Frost Core", false, {});
    CHECK(with("Frost Core", false, {"Max Sentry Quantity +2", kOnlyOne}).castsPerSecond == Approx(1.0));
    CHECK(with("Frost Core", false, {kPerQuantity}).hitDps == Approx(core.hitDps * 1.75));
    CHECK(with("Frost Core", false, {"Max Sentry Quantity +2", kOnlyOne, kPerQuantity}).hitDps == Approx(core.hitDps * 3.25));
    CHECK(with("Frost Core", false, {"Damage dealt by Sentries deployed by the supported skill is additionally increased "
                                     "based on the distance between them and the enemy, up to +38% additional damage to "
                                     "enemies in proximity"})
              .hitDps == Approx(core.hitDps * 1.38));

    // Ghost Blade Einherjar's Heroes: the card's 15% increment per Sentry, x1.12 per Sentry: one chain 1 + 1.168.
    const SkillDpsResult ghost = with("Ghost Blade Einherjar", true, {});
    CHECK(with("Ghost Blade Einherjar", true,
               {"+12% additional Multistrike Damage Increment for every 1 Sentry(ies) deployed by the supported skill"})
              .hitDps == Approx(ghost.hitDps * (93.0 * 2.168 + 185.0 * 1.168) / (93.0 * 2.15 + 185.0 * 1.15)));
    // With Erika's Stalker at 6 stacks (+78% on Multistrike attacks) and Cat's Punches' +2 initial count, the card's 2
    // attacks are both at the max count (1): both deal x1.15 x 1.78 and both explode (owner, 2026-10-30, ASSUMED until
    // tested), where without the initial count only the second does; Stalker's x1.78 reaches the first too (owner,
    // 2026-12-09: at 100% chance or more the first hit is part of the Multistrike during Stalker).
    constexpr const char* kStalker = "Gains 1 stack of Stalker for every 1 m of movement";
    constexpr const char* kVision = "At Max Multistrike Count, +1 to Max Stalker Stacks, up to +3 , until Stalker ends";
    const double stalkerOnly = with("Ghost Blade Einherjar", true, {kStalker, kVision}).hitDps;
    const double atMax = 1.15 * 1.78;
    CHECK(with("Ghost Blade Einherjar", true,
               {kStalker, kVision, "+1 to the initial Multistrike Count for every 3 stack(s) of Stalker"})
              .hitDps == Approx(stalkerOnly * (93.0 + 185.0) * 2.0 * atMax / (93.0 * (1.78 + atMax) + 185.0 * atMax)));
    // Unbroken: no Explosion (and no wait after a chain, which this one does not reach: 1.02 s a chain).
    const double ghostChain = 93.0 * 2.15 + 185.0 * 1.15;
    CHECK(with("Ghost Blade Einherjar", true,
               {"Sentries deployed by the supported skill no longer stop after performing a Multistrike and no longer "
                "cause explosions"})
              .hitDps == Approx(ghost.hitDps * 93.0 * 2.15 / ghostChain));
    // Prestige: +0.3% additional Explosion damage per 1% of the Sentry's chance (the card's 100%): x1.3.
    CHECK(with("Ghost Blade Einherjar", true,
               {"0.3% additional Detonation Hit Damage for every 1% Multistrike chance of the Sentry deployed by the "
                "supported skill. Stacks up to 200 time(s)"})
              .hitDps == Approx(ghost.hitDps * (93.0 * 2.15 + 185.0 * 1.15 * 1.3) / ghostChain));
    // Its card converts the Physical Damage to Erosion: Erosion bonuses count.
    CHECK(with("Ghost Blade Einherjar", true, {"+50% Erosion Damage"}).hitDps == Approx(ghost.hitDps * 1.5));

    // Arrow Einherjar: its buff (+8% additional Sentry Damage, multiplying, per stack) at max, 5 stacks, 10 with
    // Advancement; Arrowstorm's +1 Base Projectile Quantity counts though Projectile Quantity bonuses do not: 4 arrows
    // instead of 3 at the card's 70% Shotgun falloff, 1 + 3 x 0.3 hits instead of 1 + 2 x 0.3.
    const SkillDpsResult arrow = with("Arrow Einherjar", true, {});
    CHECK(with("Arrow Einherjar", true, {"+5 buff stack upper limit for Sentries deployed by the supported skill"}).hitDps ==
          Approx(arrow.hitDps * std::pow(1.08, 5)));
    CHECK(with("Arrow Einherjar", true, {"+1 Projectile Quantity"}).hitDps == Approx(arrow.hitDps));
    CHECK(with("Arrow Einherjar", true,
               {"+1 Base Projectile Quantity when the Sentries deployed by the supported skill reach max buffs"})
              .hitDps == Approx(arrow.hitDps * 1.9 / 1.6));
}

TEST_CASE("Forking Thunder: forked projectiles miss the dummy but feed the lines that count them") {
    auto thunder = [](std::initializer_list<const char*> lines, nlohmann::json traits = nullptr) {
        nlohmann::json build = nlohmann::json::object();
        build["skills"]["main"] = "Forking Thunder";
        nlohmann::json skill = nlohmann::json::object();
        skill["name"] = "Forking Thunder";
        build["skills"]["active"] = nlohmann::json::array({skill});
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"] = nlohmann::json::array({ring});
        if (!traits.is_null()) build["traits"] = traits;
        return loadBuild(gameData(), build);
    };
    const SkillDpsResult plain = calculateMainSkillDps(thunder({}));
    // The spear hits with both forks left (owner): Disintegration's bonus twice.
    CHECK(calculateMainSkillDps(thunder({"+20% additional Hit Damage for each remaining fork"})).hitDps ==
          Approx(plain.hitDps * 1.4));
    // 2 + 4 forked projectiles a cast (the spear not counted, owner), 1.25 casts a second, 4 s: 30 -> +90%.
    const char* generated = "+3% additional Projectile Damage for each Projectile generated by this skill recently, up to +120%";
    CHECK(calculateMainSkillDps(thunder({generated})).hitDps == Approx(plain.hitDps * 1.9));
    // +1 Projectile Quantity: 3 + 9 a cast, 60 -> capped at +120%. The spear itself stays one.
    const SkillDpsResult more = calculateMainSkillDps(thunder({generated, "+1 Projectile Quantity"}));
    CHECK(more.hitDps == Approx(plain.hitDps * 2.2));
    CHECK(more.hitsPerCast == Approx(plain.hitsPerCast));
    // Alternate Spacetime Youga's entry, two sentences run together in tlidb's data, reads as two lines.
    const BuildState youga = thunder({}, {{"tree", "The_Ultimate_One"}});
    int selvesLines = 0;
    for (const LineReport& l : youga.lines)
        if (l.source == "Alternate Spacetime Youga") {
            ++selvesLines;
            CHECK(l.ok);
        }
    CHECK(selvesLines == 2);
    // Its "+50% additional Projectile Speed" is an additional bonus that Selves effect does not scale.
    bool speed = false;
    for (const Mod& m : youga.mods.mods())
        if (m.source == "Alternate Spacetime Youga" && m.stat == "ProjectileSpeed") {
            speed = true;
            CHECK(m.type == ModType::Additional);
            CHECK(m.value == Approx(50));
            CHECK(m.effectStat.empty());
        }
    CHECK(speed);
    // Not with the base trait switched off (owner, 2026-12-08).
    for (const LineReport& l : thunder({}, {{"tree", "The_Ultimate_One"}, {"base_off", true}}).lines)
        CHECK(l.source != "Alternate Spacetime Youga");
}

TEST_CASE("Terra: cast with every charge back, +26% each, added together (owner, 2026-12-23)") {
    // tlidb manual + owner: charges add up, the bonus lasts the whole Terra, a recast replaces the Terra.
    const SkillDpsResult plain = skillWith("Test Terra", {});
    REQUIRE(plain.dps > 0.0);
    const double perCharge = plain.dps / 1.26;   // 1 charge by default; 3 charges add up to +78%
    CHECK(skillWith("Test Terra", {"Max Terra Charge Stacks +2"}).dps == Approx(perCharge * 1.78));
    // 21 charges take 10.5 s: the cast waits for them, and the 6 s Terra is gone the rest of the time.
    CHECK(skillWith("Test Terra", {"Max Terra Charge Stacks +20"}).dps == Approx(perCharge * (1 + 0.26 * 21) * 6.0 / 10.5));
    // Faster restoring: 0.25 s, 24 restored, capped at 21. Longer Terra: 9 s.
    CHECK(skillWith("Test Terra", {"Max Terra Charge Stacks +20", "+100% Terra Charge Recovery Speed"}).dps ==
          Approx(perCharge * (1 + 0.26 * 21)));
    CHECK(skillWith("Test Terra", {"Max Terra Charge Stacks +20", "+50% Terra Skill Duration"}).dps ==
          Approx(perCharge * (1 + 0.26 * 21) * 9.0 / 10.5));
    // Kingly Armor sets the speed instead: 50% of default is a 1 s restore, 21 s for them all.
    CHECK(skillWith("Test Terra", {"Max Terra Charge Stacks +20", "+100% Terra Charge Recovery Speed",
                                   "Terra Charge's Restoration Speed is set to 50% of the default value"}).dps ==
          Approx(perCharge * (1 + 0.26 * 21) * 6.0 / 21.0));
    // The Config sets the count.
    CHECK(skillWith("Test Terra", {}, {{"terra charges consumed", 0}}).dps == Approx(perCharge));
}

TEST_CASE("Flame Jet's Fire Bombs, Storm Field's Currents targets, Nether Grasp, Voltaic Ripple, Tidewell's Slow") {
    // Flame Jet (owner): 2 Fire Bombs land with each eruption (the eruption's own hit too, ASSUMED): 10 + 2 x 100,
    // twice a second. Storm Field: the dummy and you are 2 Currents targets (+6%), no Thunderstrike.
    const SkillDpsResult jet = skillWith("Test Jet", {});
    const SkillDpsResult field = skillWith("Test Field", {});
    CHECK(jet.castsPerSecond == Approx(2.0));
    CHECK(field.castsPerSecond == Approx(1.0));
    CHECK(jet.hitDps / field.hitDps == Approx(210.0 * 2 / (100.0 * 1.06)));
    // Flame Jet's supports (owner, 2026-12-02): Eruption Interval x (1 + bonus); Furnace's "+2 erupted Fire Bomb(s)"
    // all hit (10 + 4 x 100); Scorched Earth's interval no longer shortened by Cast Speed.
    CHECK(skillWith("Test Jet", {"+48% Eruption Interval for the supported skill"}).castsPerSecond == Approx(2.0 / 1.48));
    CHECK(skillWith("Test Jet", {"-30% Eruption Interval for the supported skill"}).castsPerSecond == Approx(2.0 / 0.7));
    CHECK(skillWith("Test Jet", {"+2 erupted Fire Bomb(s) for the supported skill"}).hitDps == Approx(jet.hitDps * 410.0 / 210.0));
    CHECK(skillWith("Test Jet", {"+50% Cast Speed"}).castsPerSecond == Approx(3.0));
    CHECK(skillWith("Test Jet", {"+50% Cast Speed", "The supported skill's Eruption Interval is no longer affected by Cast Speed"})
              .castsPerSecond == Approx(2.0));
    // 3 targets: the Thunderstrike joins (100 + 200) and +9%; the boost stops at 8 targets.
    CHECK(skillWith("Test Field", {}, {{"currents targets", 3}}).hitDps == Approx(field.hitDps * 3 * 1.09 / 1.06));
    CHECK(skillWith("Test Field", {}, {{"currents targets", 12}}).hitDps == Approx(field.hitDps * 3 * 1.24 / 1.06));
    // Nether Grasp hits every 0.5 s whatever the Cast Speed (owner).
    CHECK(skillWith("Test Grasp", {}).castsPerSecond == Approx(2.0));
    CHECK(skillWith("Test Grasp", {"+50% Cast Speed"}).castsPerSecond == Approx(2.0));
    // Voltaic Ripple rolls 50%-150%: 100% on average, 116.7% with Lucky Damage (owner).
    const double ripple = skillWith("Test Ripple", {}).dps;
    CHECK(skillWith("Test Ripple", {"Lucky Damage"}).dps == Approx(ripple * 7 / 6));
    // Tidewell: +5% additional Hit Damage per Slow stack, the dummy at 5 (owner).
    const double bolt = skillWith("Test Bolt", {}).hitDps;
    const char* slow = "This skill deals +5% additional Hit Damage to an enemy for every stack of Slow that enemy has";
    CHECK(skillWith("Test Bolt", {slow}).hitDps == Approx(bolt * 1.25));
    CHECK(skillWith("Test Bolt", {slow}, {{"slow stacks", 2}}).hitDps == Approx(bolt * 1.10));
    // Barrage Wave Interval shortens a Barrage Terra's waves (owner).
    CHECK(skillWith("Test Star", {"-50% Barrage Wave Interval"}).castsPerSecond == Approx(2.5));
}

TEST_CASE("Canvas supports carry their card's fixed lines at every star (owner's 1-star Blitz Strike tooltip, 2026-12-03)") {
    // A saved 1-star Blitz Strike holds only its first fixed line and its star's line; the card's other lines (the
    // Shotgun Effect while the buff is up, ...) still apply, and its "+20% additional damage" is the 5-star bonus only.
    auto run = [](nlohmann::json supports) {
        nlohmann::json build = nlohmann::json::object();
        build["skills"]["main"] = "Corrosive Throw";
        build["skills"]["active"] = nlohmann::json::array({{{"name", "Corrosive Throw"}, {"supports", supports}}});
        return loadBuild(gameData(), build);
    };
    const nlohmann::json blitz = {
        {"name", "Corrosive Throw: Blitz Strike (Noble)"}, {"stars", 1}, {"tier", "2"},
        {"lines", {"Every 3 s, the next time the supported skill is cast, Blinks forward by up to 8 m or to the highest "
                   "rarity enemy within 8 m, then gains a buff that lasts for 2 s",
                   "-4% additional damage for the supported skill"}}};
    const BuildState with = run(nlohmann::json::array({blitz}));
    auto count = [&](const std::string& stat) {
        return std::ranges::count_if(with.mods.mods(), [&](const Mod& m) { return m.stat == stat; });
    };
    CHECK(count("ShotgunWhileBlitz") == 1);
    CHECK(count("BlitzInterval") == 1);   // the saved Blink line, not added a second time
    // Only the star line's -4%: no +20% from the card.
    double additional = 0.0;
    for (const Mod& m : with.mods.mods())
        if (m.stat == "Damage" && m.type == ModType::Additional && m.source.find("Blitz Strike") != std::string::npos)
            additional += m.value;
    CHECK(additional == Approx(-4.0));
}

TEST_CASE("Rushed is on by default (player feedback, 2026-12-08); Blitz Strike's Blinks keep 'moved recently' on (owner, 2026-12-03)") {
    // Rushed ("+30% additional damage if you have recently moved more than 5 m"): a build that carries it moves enough
    // for it. Blitz Strike's Blink every ~3 s is movement, so "moved recently" is on too (21.9M run against 22.31M).
    auto load = [](bool blitz, nlohmann::json config = nlohmann::json::object()) {
        nlohmann::json build = nlohmann::json::object();
        build["skills"]["main"] = "Corrosive Throw";
        nlohmann::json supports = nlohmann::json::array();
        if (blitz)
            supports.push_back({{"name", "Corrosive Throw: Blitz Strike (Noble)"}, {"stars", 1}, {"tier", "2"},
                                {"lines", {"-4% additional damage for the supported skill"}}});
        build["skills"]["active"] = nlohmann::json::array({{{"name", "Corrosive Throw"}, {"supports", supports}}});
        build["items"] = nlohmann::json::array(
            {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"+30% additional damage if you have recently moved more than 5 m"}}}});
        build["config"] = std::move(config);
        return loadBuild(gameData(), build);
    };
    CHECK(load(false).config.flag("recently moved more than 5 m"));
    // The user's setting wins: a build saved with Rushed's switch off keeps it off, with Blitz Strike too.
    CHECK_FALSE(load(false, {{"flags_off", {"recently moved more than 5 m"}}}).config.flag("recently moved more than 5 m"));
    CHECK_FALSE(load(true, {{"flags_off", {"recently moved more than 5 m"}}}).config.flag("recently moved more than 5 m"));
    const BuildState with = load(true);
    CHECK(with.config.flag("recently moved more than 5 m"));
    CHECK(with.config.flag("moved recently"));
}

TEST_CASE("Thunder Core's Jumps, Formation Breaker and Origin Tartarus's Sentry lines") {
    // Owner, 2026-10-30.
    auto run = [](const char* skill, std::initializer_list<const char*> lines, nlohmann::json config = nlohmann::json::object()) {
        nlohmann::json build = nlohmann::json::object();
        build["skills"]["main"] = skill;
        build["skills"]["active"] = nlohmann::json::array({nlohmann::json{{"name", skill}}});
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"] = nlohmann::json::array({ring});
        if (!config.empty()) build["config"] = config;
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    const nlohmann::json numbed = {{"flags", {"numbed"}}};
    // Thunder Core: no Jumps of its own; each one hits the dummy again at its card's 70% falloff (the player by the Sentry).
    const SkillDpsResult thunder = run("Thunder Core", {});
    CHECK(thunder.hitsPerCast == Approx(1.0));
    CHECK(run("Thunder Core", {"+4 Jumps for the supported skill"}).hitDps == Approx(thunder.hitDps * 2.2));
    // Augmentation: x1.08 for every Jump, multiplying.
    CHECK(run("Thunder Core", {"+4 Jumps for the supported skill",
                               "+8% additional Hit Damage (multiplies) for the supported skill for every Jump"})
              .hitDps == Approx(thunder.hitDps * 2.2 * std::pow(1.08, 4)));
    // Lightning Lasso: no Jumps; 2 bolts, 3 at a Numbed dummy, the later ones at 30%.
    constexpr const char* kLasso = "The supported skill cannot Jump, launches 2 bolt(s) of lightning in its base state, and "
                                   "launches 1 additional bolt of lightning at Numbed enemies within 10m nearby, up to "
                                   "4 bolts of lightning";
    CHECK(run("Thunder Core", {kLasso, "+4 Jumps for the supported skill"}).hitsPerCast == Approx(1.3));
    CHECK(run("Thunder Core", {kLasso}, numbed).hitsPerCast == Approx(1.6));
    // Electric Field: the Numbed dummy, +6% additional Cast Frequency.
    constexpr const char* kField = "For each Numbed enemy within 10m of a Sentry generated by this skill, +6% additional "
                                   "Sentry Cast Frequency. Stacks up to 8 time(s)";
    CHECK(run("Thunder Core", {kField}).castsPerSecond == Approx(thunder.castsPerSecond));
    CHECK(run("Thunder Core", {kField}, numbed).castsPerSecond == Approx(thunder.castsPerSecond * 1.06));

    // Formation Breaker: the dummy by the Sentries takes +30%; no Sentries, nothing.
    const SkillDpsResult frost = run("Frost Core", {});
    CHECK(run("Frost Core", {"+30% additional damage taken by enemies in proximity to Sentries"}).hitDps == Approx(frost.hitDps * 1.3));
    const double bolt = run("Split Firebolt", {}).hitDps;
    CHECK(run("Split Firebolt", {"+30% additional damage taken by enemies in proximity to Sentries"}).hitDps == Approx(bolt));
    // Its Demolisher Charge on each placement of a Sentry, at most every 0.25 s (owner, 2026-12-05: your casts that place
    // them, not their attacks; ASSUMED you keep placing at your Cast Speed): the Sentries' casts consume them. At 1
    // Sentry cast a second every one consumes a charge; at 6 a second (4 Sentries, +50% Cast Frequency) the placements'
    // share of them.
    constexpr const char* kCharge = "Gains Demolisher Charge when using Sentry Skills. Interval: 0.25s";
    constexpr const char* kConsumed = "+40% additional skill damage when Demolisher Charge is consumed";
    CHECK(run("Frost Core", {kCharge, kConsumed}).hitDps == Approx(frost.hitDps * 1.4));
    // Triggered Sentries are not used (owner, 2026-12-26).
    const nlohmann::json triggered = {{{"name", "Activation Medium: Sentry"}, {"lines", nlohmann::json::array()}}};
    auto core = [&](std::vector<std::string> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Frost Core";
        build["skills"]["active"] = {{{"name", "Frost Core"}, {"supports", triggered}}};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        return calculateMainSkillDps(loadBuild(gameData(), build)).hitDps;
    };
    CHECK(core({kCharge, kConsumed}) == Approx(core({})));
    const SkillDpsResult fast = run("Frost Core", {"Max Sentry Quantity +3", "+50% Sentry Skill cast frequency"});
    CHECK(fast.castsPerSecond == Approx(6.0));
    REQUIRE(fast.sentryPlacementsPerSecond > 1.0);
    REQUIRE(fast.sentryPlacementsPerSecond < 4.0);
    CHECK(run("Frost Core", {"Max Sentry Quantity +3", "+50% Sentry Skill cast frequency", kCharge, kConsumed}).hitDps ==
          Approx(fast.hitDps * (1.0 + 0.4 * fast.sentryPlacementsPerSecond / 6.0)));

    // Origin Tartarus (follower lines): Bond of Archery's +1 Max Sentry Quantity and its penalty to non-Sentry skills,
    // Sentry Array Deployment's Multifaceted Guard, Clinging Curse per Curse on the dummy; its own skill's lines nothing.
    CHECK(run("Frost Core", {"+1 to Max Sentry Quantity for the caster and you if there is a Sentry placed by this skill"})
              .castsPerSecond == Approx(2.0));
    CHECK(run("Split Firebolt", {"-50% additional Non-Sentry Skill Damage for you"}).hitDps == Approx(bolt * 0.5));
    CHECK(run("Frost Core", {"-50% additional Non-Sentry Skill Damage for you"}).hitDps == Approx(frost.hitDps));
    CHECK(run("Frost Core", {"Sentry Array Deployment : Your Main Skill is supported by Lv. 20 Multifaceted Guard"})
              .castsPerSecond == Approx(2.0));
    CHECK(run("Frost Core", {"Clinging Curse : +3% additional damage taken by enemies within the area of Sentries summoned "
                             "by this skill for each Curse affecting them"},
              {{"vars", {{"curses on enemy", 2}}}})
              .hitDps == Approx(frost.hitDps * 1.06));
    CHECK(run("Frost Core", {"Close Guard Sentry : +200% additional Cooldown Recovery Speed for this skill"}).hitDps ==
          Approx(frost.hitDps));
}

// Some cards glue the tag to the damage type ("Deals 560-839 SpellCold Damage."): the type is still read, so Frost Core
// is priced as Cold, exactly like a copy of its card that spells it "Spell Cold".
TEST_CASE("Damage lines with the tag glued to the type (SpellCold) give the skill its damage type") {
    const GameData& data = gameData();
    GameData copy = data;
    nlohmann::json twin = *data.skill("Frost Core");
    twin["name"] = "Zz Unglued Frost Core";
    for (auto& level : twin["levels"])
        for (auto& line : level["text"])
            if (line.get<std::string>() == "Deals 560-839 SpellCold Damage.") line = "Deals 560-839 Spell Cold Damage.";
    copy.skills["Zz Unglued Frost Core"] = twin;
    auto load = [](const GameData& d, const char* skill) {
        nlohmann::json build = nlohmann::json::object();
        build["skills"]["main"] = skill;
        build["skills"]["active"] = nlohmann::json::array({nlohmann::json{{"name", skill}}});
        return loadBuild(d, build);
    };
    const BuildState frost = load(copy, "Frost Core");
    const BuildState unglued = load(copy, "Zz Unglued Frost Core");
    CHECK(unglued.main.damageType == DamageType::Cold);
    CHECK(frost.main.damageType == DamageType::Cold);
    CHECK(frost.main.baseMin == Approx(560.0));
    CHECK(frost.main.baseMax == Approx(839.0));
    CHECK(calculateMainSkillDps(frost).hitDps == Approx(calculateMainSkillDps(unglued).hitDps));
    CHECK(calculateMainSkillDps(frost).hitDps > 0.0);

    CHECK(load(data, "Fire Burst").main.damageType == DamageType::Fire);
    CHECK(load(data, "Ice Bond").main.damageType == DamageType::Cold);
    CHECK(load(data, "Sparkle").main.damageType == DamageType::Lightning);
    CHECK(load(data, "Thunder Core").main.damageType == DamageType::Lightning);
    CHECK(load(data, "Thundercloud").main.damageType == DamageType::Lightning);
    // Split Firebolt's first line is unglued; its Small Fireball ("337-506 SpellFire") is the third part.
    const BuildState bolt = load(data, "Split Firebolt");
    CHECK(bolt.main.damageType == DamageType::Fire);
    REQUIRE(bolt.main.spellParts.size() == 3);
    CHECK(bolt.main.spellParts[2].name == "small fireball");
    CHECK(bolt.main.spellParts[2].min == Approx(337.0));
}

TEST_CASE("Projectile Speed bonuses as additional damage: increased bonuses only, up to the cap") {
    // Owner, 2026-10-28: additional Projectile Speed is not a bonus for this. ASSUMED: the cap is on the speed bonus.
    const double plain = skillWith("Test Arrows", {}).hitDps;
    CHECK(skillWith("Test Arrows", {"+100% Projectile Speed"}).hitDps == Approx(plain * 1.25));
    CHECK(skillWith("Test Arrows", {"+100% Projectile Speed", "-20% additional Projectile Speed"}).hitDps == Approx(plain * 1.25));
    CHECK(skillWith("Test Arrows", {"+300% Projectile Speed"}).hitDps == Approx(plain * 1.5));
    CHECK(skillWith("Test Arrows", {"+100% Projectile Speed", "Increases the Projectile Speed additional damage bonus for "
                                                              "the supported skill to 30%"}).hitDps == Approx(plain * 1.3));
    CHECK(skillWith("Test Strike", {"+100% Projectile Speed"}).hitDps == Approx(skillWith("Test Strike", {}).hitDps));
}

TEST_CASE("Gale: a share of the increased Projectile Speed bonus as additional Projectile Damage") {
    // Owner, 2026-10-30: additional Projectile Speed (Forking Thunder's Selves +50%) does not count, as for Rain of Arrows.
    constexpr const char* kGale = "60% of the Projectile Speed bonus is also applied to the additional bonus for Projectile Damage";
    const double plain = skillWith("Test Arrow", {"+100% Projectile Speed"}).hitDps;
    CHECK(skillWith("Test Arrow", {kGale, "+100% Projectile Speed"}).hitDps == Approx(plain * 1.6));
    CHECK(skillWith("Test Arrow", {kGale, "+100% Projectile Speed", "+50% additional Projectile Speed"}).hitDps ==
          Approx(plain * 1.6));
    CHECK(skillWith("Test Strike", {kGale, "+100% Projectile Speed"}).hitDps ==
          Approx(skillWith("Test Strike", {"+100% Projectile Speed"}).hitDps));
}

TEST_CASE("Mobility Skills: cast every 4 s for their effects, the cast time taken from the main skill") {
    // Owner, 2026-10-28.
    auto run = [](const std::string& skill, std::initializer_list<const char*> lines, bool leap, bool used) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"][0]["name"] = skill;
        if (leap) build["skills"]["active"].push_back({{"name", "Test Leap"}});
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        // Off is said in the Config: an equipped Mobility Skill turns the switch on by default (player feedback, 2026-12-08).
        build["config"][used ? "flags" : "flags_off"].push_back("used mobility skill recently");
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const SkillDpsResult plain = run("Test Strike", {}, false, false);
    const double aps = plain.castsPerSecond;
    const double share = 1.0 - 1.0 / aps / 4.0;   // one Leap (at the same speed) every 4 s
    // Nothing happens with the switch off; with it the Leap costs its cast time.
    CHECK(run("Test Strike", {}, true, false).hitDps == Approx(plain.hitDps));
    CHECK(run("Test Strike", {}, true, true).hitDps == Approx(plain.hitDps * share));
    // "+10% additional damage for 4s after using Mobility Skills" stays up.
    const char* after = "+10% additional damage for 4s after using Mobility Skills";
    CHECK(run("Test Strike", {after}, true, true).hitDps == Approx(plain.hitDps * share * 1.1));
    CHECK(run("Test Strike", {after}, false, false).hitDps == Approx(plain.hitDps));
    // Nether King's Shadow Strike effect: 2 full casts per Leap and +5% Shadow Strike damage.
    const double spike = run("Test Spike", {}, false, false).hitDps;
    const SkillDpsResult king = run("Test Spike", {"+5% additional Shadow Strike Skill Damage for 4s after casting an Attack "
                                                   "Mobility Skill",
                                                   "Triggers the Main Shadow Strike Skill 2 time(s) when casting an Attack "
                                                   "Mobility Skill"},
                                    true, true);
    CHECK(king.hitDps == Approx(spike * share * 1.05 * (1.0 + 0.5 / (aps * share))));
    // No time cost when the main skill is not cast by hand (owner): an Activation Medium casts it here.
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["main"] = "Test Strike";
    build["skills"]["active"][0]["name"] = "Test Strike";
    build["skills"]["active"][0]["supports"] = {{{"name", "Activation Medium: Start"}}};
    build["skills"]["active"].push_back({{"name", "Test Leap"}});
    build["config"]["flags"].push_back("used mobility skill recently");
    const BuildState state = loadBuild(attackData(), build);
    CHECK(state.main.autoCast);
    nlohmann::json alone = attackBuild(false, false);
    alone["skills"]["main"] = "Test Strike";
    alone["skills"]["active"][0]["name"] = "Test Strike";
    alone["skills"]["active"][0]["supports"] = {{{"name", "Activation Medium: Start"}}};
    CHECK(calculateMainSkillDps(state).hitDps == Approx(calculateMainSkillDps(loadBuild(attackData(), alone)).hitDps));
}

TEST_CASE("An equipped Mobility Skill turns 'used mobility skill recently' on by default (player feedback, 2026-12-08)") {
    auto load = [](bool leap, nlohmann::json config) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Strike";
        build["skills"]["active"][0]["name"] = "Test Strike";
        if (leap) build["skills"]["active"].push_back({{"name", "Test Leap"}});
        build["config"] = std::move(config);
        return loadBuild(attackData(), build);
    };
    CHECK_FALSE(load(false, nlohmann::json::object()).config.flag("used mobility skill recently"));
    CHECK(load(true, nlohmann::json::object()).config.flag("used mobility skill recently"));
    // The user's setting wins: a build saved with the switch off keeps it off, and the DPS has no Leap in it.
    const BuildState off = load(true, {{"flags_off", {"used mobility skill recently"}}});
    CHECK_FALSE(off.config.flag("used mobility skill recently"));
    CHECK(calculateMainSkillDps(off).hitDps == Approx(calculateMainSkillDps(load(false, nlohmann::json::object())).hitDps));
    CHECK(calculateMainSkillDps(load(true, nlohmann::json::object())).hitDps <
          calculateMainSkillDps(off).hitDps);   // the Leap's cast time comes off the main skill
}

TEST_CASE("Hand Cast box off: the main skill only by triggers, a Mobility skill cast by hand all the time (owner, 2026-12-04)") {
    // A Rehan jumping with Groundshaker: Wrathful Vault and Banishment: Shadow Strike casting Frost Spike: the main
    // skill's slot not cast by hand, the Mobility skill cast all the time at its own rate, each cast triggering 2 casts.
    const char* buff = "+5% additional Shadow Strike Skill Damage for 4s after casting an Attack Mobility Skill";
    const char* triggers = "Triggers the Main Shadow Strike Skill 2 time(s) when casting an Attack Mobility Skill";
    auto build = [&](bool byHand, bool leap) {
        nlohmann::json b = attackBuild(false, false);
        b["skills"]["main"] = "Test Spike";
        b["skills"]["active"][0]["name"] = "Test Spike";
        if (!byHand) b["skills"]["active"][0]["hand_cast"] = false;
        if (leap) b["skills"]["active"].push_back({{"name", "Test Leap"}});
        b["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {buff, triggers}}});
        return b;
    };
    const SkillDpsResult spike = calculateMainSkillDps(loadBuild(attackData(), build(true, false)));
    nlohmann::json leapMain = build(true, true);
    leapMain["skills"]["main"] = "Test Leap";
    leapMain["skills"]["real_main"] = "Test Spike";
    const SkillDpsResult leap = calculateMainSkillDps(loadBuild(attackData(), leapMain));
    REQUIRE(leap.castsPerSecond > 0.0);
    const BuildState state = loadBuild(attackData(), build(false, true));
    REQUIRE(state.handMobility);
    CHECK(state.main.neverByHand);
    const SkillDpsResult r = calculateMainSkillDps(state);
    CHECK(r.castsPerSecond == Approx(2.0 * leap.castsPerSecond));
    CHECK(r.hitDps == Approx(spike.hitDps / spike.castsPerSecond * 2.0 * leap.castsPerSecond * 1.05));
    CHECK(r.handMobilityDps == Approx(leap.dps));
    CHECK(r.dps == Approx(r.hitDps + leap.dps));
    // With no Mobility skill nothing casts it.
    const BuildState alone = loadBuild(attackData(), build(false, false));
    CHECK_FALSE(alone.handMobility);
    CHECK(calculateMainSkillDps(alone).dps == 0.0);
}

TEST_CASE("Hand Cast box off: a hand-cast Empower's buff is off, one on an Activation Medium stays (owner, 2026-12-04)") {
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["main"] = "Test Shot";
    build["skills"]["active"] = nlohmann::json::array({{{"name", "Test Shot"}}});
    const double plain = calculateMainSkillDps(loadBuild(attackData(), build)).dps;
    build["skills"]["active"].push_back({{"name", "Test Aim"}});
    build["config"]["vars"]["test aim uptime"] = 1.0;
    const double aimed = calculateMainSkillDps(loadBuild(attackData(), build)).dps;
    REQUIRE(aimed != Approx(plain));
    build["skills"]["active"][1]["hand_cast"] = false;
    CHECK(calculateMainSkillDps(loadBuild(attackData(), build)).dps == Approx(plain));
    build["skills"]["active"][1]["supports"] = {{{"name", "Activation Medium: Start"}}};
    CHECK(calculateMainSkillDps(loadBuild(attackData(), build)).dps == Approx(aimed));
}

TEST_CASE("Terra eruptions hit every interval, shortened by plain Cast Speed") {
    const SkillDpsResult star = skillWith("Test Star", {});
    CHECK(star.castsPerSecond == Approx(1 / 0.8));
    CHECK(star.hitsPerCast == Approx(1 + 2 * 0.3));   // 3 Comets, the later two at 30% (Shotgun Effect)
    CHECK(skillWith("Test Star", {"+25% Cast Speed"}).castsPerSecond == Approx(1.25 / 0.8));
    CHECK(skillWith("Test Star", {"+25% additional Cast Speed"}).castsPerSecond == Approx(1 / 0.8));
    // Fewer Comets landing on the dummy (they fall anywhere in the Terra).
    CHECK(skillWith("Test Star", {}, {{"projectiles hitting the dummy", 2}}).hitsPerCast == Approx(1.3));
    // Owner, 2026-11-01: each Comet wave is a fresh wave; the Comets take 80% of "damage increase per wave" as
    // increased Hit Damage, the same on every wave (+60% per wave -> +48%).
    const double plain = star.hitDps;
    CHECK(skillWith("Test Star", {"Barrage Skills +60% damage increase per wave"}).hitDps ==
          Approx(skillWith("Test Star", {"+48% Hit Damage"}).hitDps));
    CHECK(skillWith("Test Star", {"Barrage Skills +60% damage increase per wave"}).hitDps > plain);
}

TEST_CASE("Immolating World: True Flame Immolation replaces the main skill, 233 per Blessing stack consumed") {
    // Owner, 2026-10-28: 233 per Focus or Tenacity stack consumed at level 20; each cast refills 2.5% of their max per
    // 1% Cooldown Recovery Speed, so 40% refills them fully and 20% half; only triggered.
    const char* replaces = "Replaces the Main Skill with Lv. 20 True Flame Immolation";
    const char* trigger = "Triggers a Main Skill once every 0.5 s while having at least 20 Max Blessing Stack(s). The "
                          "interval is affected by Cast Speed";
    // 10 max stacks of each Blessing: 30 for the trigger, 20 Focus and Tenacity to consume.
    auto run = [&](const char* recovery) {
        return skillWith("Test Bolt", {replaces, trigger, "+6 to Max Tenacity Blessing Stacks", "+6 to Max Focus Blessing Stacks",
                                       "+6 to Max Agility Blessing Stacks", recovery});
    };
    const SkillDpsResult full = run("+40% Cooldown Recovery Speed"), half = run("+20% Cooldown Recovery Speed");
    REQUIRE(full.hitDps > 0.0);
    CHECK(full.castsPerSecond == Approx(2.0));   // 30 max stacks: once every 0.5 s
    CHECK(full.hitDps == Approx(half.hitDps * 2.0));   // 20 stacks consumed against 10
    // Its Cold damage is all converted to Fire.
    bool converted = false;
    for (const auto& f : full.factors) converted = converted || f.name.find("Conversion") != std::string::npos;
    CHECK(converted);
}

TEST_CASE("Spell Tangle: 2 Tangles at base, + Max Tangle Quantity up to 4; Nether King's Tangle Damage per minion Life") {
    // Owner, 2026-11-01: each Tangle casts at your Cast Speed. Owner, 2026-11-02: 1 Tangle affects a target at a time
    // (more with "You can apply N additional Tangle(s) to enemies"), unless the Nether King's "Tangle attaches to Minions
    // instead of enemies" puts them on the build's minions, where all of them work.
    auto tangled = [](std::initializer_list<const char*> lines, const nlohmann::json& vars = nlohmann::json::object(),
                      bool minions = false, bool troop = false) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Bolt";
        build["skills"]["active"][0]["name"] = "Test Bolt";
        build["skills"]["active"][0]["supports"] = {{{"name", "Spell Tangle"}}};
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        if (minions) {
            build["skills"]["active"].push_back({{"name", "Test Magus"}});
            ring["lines"].push_back("Tangle attaches to Minions instead of enemies");
        }
        if (troop) build["skills"]["active"].push_back({{"name", "Test Troop"}});
        build["items"].push_back(ring);
        if (!vars.empty()) build["config"]["vars"] = vars;
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const SkillDpsResult plain = skillWith("Test Bolt", {});
    const SkillDpsResult one = tangled({});
    CHECK(plain.tangles == 1.0);
    CHECK(one.tangles == 1.0);
    CHECK(one.dps == Approx(plain.dps));
    CHECK(tangled({"+2 Max Tangle Quantity"}).tangles == 1.0);
    CHECK(tangled({"+2 Max Tangle Quantity", "You can apply 1 additional Tangle(s) to enemies"}).tangles == 2.0);
    // Manifold Entanglement makes no Tangles on its own, only Spell Tangle and Activation Medium: Tangle do (owner,
    // 2026-12-26); beside Spell Tangle it changes no count.
    {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Bolt";
        build["skills"]["active"][0]["name"] = "Test Bolt";
        build["skills"]["active"][0]["supports"] = {{{"name", "Manifold Entanglement"}}};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                                  {"lines", {"+2 Max Tangle Quantity", "You can apply 1 additional Tangle(s) to enemies"}}});
        CHECK(calculateMainSkillDps(loadBuild(attackData(), build)).tangles == 1.0);
        CHECK(calculateMainSkillDps(loadBuild(attackData(), build)).castsPerSecond == Approx(plain.castsPerSecond));
        build["skills"]["active"][0]["supports"] = {{{"name", "Spell Tangle"}}, {{"name", "Manifold Entanglement"}}};
        CHECK(calculateMainSkillDps(loadBuild(attackData(), build)).tangles == 2.0);
        // On a card's own data: without a Tangle its casts keep the exact Cast Speed.
        nlohmann::json real = attackBuild(false, false);
        real["skills"]["main"] = "Chromatic Shot";
        real["skills"]["active"] = {{{"name", "Chromatic Shot"}, {"supports", {{{"name", "Manifold Entanglement"}, {"level", 20}}}}}};
        real["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                                 {"lines", {"+114.5% Cast Speed", "You can apply 1 additional Tangle(s) to enemies"}}});
        const SkillDpsResult alone = calculateMainSkillDps(loadBuild(gameData(), real));
        CHECK(alone.tangles == 1.0);
        CHECK(alone.castsPerSecond == Approx(1.54 * 2.145));
    }
    // The Sheet's Additional Tangle Attach Quantity (owner, 2026-11-22: after Max Tangle Quantity, as the game's sheet),
    // only with a line that adds to it and while it limits the Tangles.
    {
        const SkillDpsResult attach = tangled({"+2 Max Tangle Quantity", "You can apply 1 additional Tangle(s) to enemies"});
        REQUIRE(sheetRow(attach, "Additional Tangle Attach Quantity"));
        CHECK(sheetRow(attach, "Additional Tangle Attach Quantity")->group == "Damage");
        CHECK(sheetRow(attach, "Additional Tangle Attach Quantity")->value == "1");
        CHECK_FALSE(sheetRow(tangled({"+2 Max Tangle Quantity"}), "Additional Tangle Attach Quantity"));
        CHECK_FALSE(sheetRow(tangled({"You can apply 1 additional Tangle(s) to enemies"}, {}, true), "Additional Tangle Attach Quantity"));
    }
    // On minions: every Tangle works.
    const SkillDpsResult two = tangled({}, {}, true);
    CHECK(two.tangles == 2.0);
    CHECK(tangled({"+2 Max Tangle Quantity"}, {}, true).tangles == 4.0);
    CHECK(tangled({"+5 Max Tangle Quantity"}, {}, true).tangles == 4.0);
    CHECK(tangled({"+2 Max Tangle Quantity"}, {}, true).dps == Approx(two.dps * 2));
    // The line without minions in the build does nothing.
    CHECK(tangled({"Tangle attaches to Minions instead of enemies"}).tangles == 1.0);
    // Dormant Entanglement (tlidb): +40% additional Tangle Damage for each inactivated Tangle: 4 Tangles, 1 active, 3
    // inactive is +120%; on minions none is inactive.
    CHECK(tangled({"+2 Max Tangle Quantity", "Has Dormant Entanglement"}).dps ==
          Approx(tangled({"+2 Max Tangle Quantity"}).dps * 2.2));
    CHECK(tangled({"+2 Max Tangle Quantity", "Has Dormant Entanglement"}, {}, true).dps ==
          Approx(tangled({"+2 Max Tangle Quantity"}, {}, true).dps));
    CHECK(parseModLine("Has Dormant Entanglement").mods.at(0).stat == "DormantEntanglement");
    // "+1% additional Tangle Damage for every 80 Max Life the nearest Synthetic Troop Minion has, up to +130%": the
    // minion's Max Life is the Config's; Tangles only, and only with a Synthetic Troop skill slotted.
    const char* nether = "When Tangle casts a skill, +1% additional Tangle Damage for every 80 Max Life the nearest "
                         "Synthetic Troop Minion has, up to +130%";
    const SkillDpsResult withTroop = tangled({}, {}, false, true);
    CHECK(tangled({nether}, {{"synthetic troop max life", 8000}}, false, true).dps == Approx(withTroop.dps * 2.0));
    CHECK(tangled({nether}, {{"synthetic troop max life", 20000}}, false, true).dps == Approx(withTroop.dps * 2.3));
    CHECK(tangled({nether}, {}, false, true).dps == Approx(withTroop.dps));
    CHECK(tangled({nether}, {{"synthetic troop max life", 8000}}).dps == Approx(one.dps));
    CHECK(skillWith("Test Bolt", {nether}, {{"synthetic troop max life", 8000}}).dps == Approx(plain.dps));
}

TEST_CASE("Supports over the character's Energy leave none remaining: Lich's Dirge gives no bonus for it") {
    // A level 1 character with five supports has far less Energy than they need.
    auto run = [](const char* line, int level) {
        nlohmann::json build = attackBuild(false, false);
        build["character_level"] = level;
        build["skills"]["main"] = "Fire Burst";
        build["skills"]["active"] = {{{"name", "Fire Burst"}, {"supports", nlohmann::json::array()}}};
        for (int i = 0; i < 5; ++i) build["skills"]["active"][0]["supports"].push_back({{"name", "Multiple Projectiles"}, {"level", 20}});
        if (line) build["items"].push_back({{"slot", "Belt"}, {"name", "Test Belt"}, {"lines", {line}}});
        return loadBuild(gameData(), build);
    };
    const char* dirge = "-2% additional damage for every 1 remaining Energy, up to -50%";
    const BuildState poor = run(dirge, 1);
    CHECK(poor.config.var("energy spent").value_or(0.0) > poor.config.var("energy").value_or(0.0));
    CHECK(poor.config.var("remaining energy").value_or(-1.0) == 0.0);
    CHECK(calculateMainSkillDps(poor).dps == Approx(calculateMainSkillDps(run(nullptr, 1)).dps));
}

TEST_CASE("Energy: character level, item Energy and Max Energy feed remaining Energy lines") {
    // Level 100 gives 104 (a player's in-game Energy panel, 2026-12-31), + 122 on the two-handed weapon = 226: +45% at +1% per 5.
    nlohmann::json build = attackBuild(false, false);
    build["config"]["vars"]["character level"] = 100;
    build["items"][0]["energy"] = 122;
    const double plain = calculateMainSkillDps(loadBuild(attackData(), build)).dps;
    nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"},
                           {"lines", {"+1% additional damage and +1% additional Minion Damage for every 5 remaining Energy, up to +50% additional damage"}}};
    build["items"].push_back(ring);
    BuildState b = loadBuild(attackData(), build);
    CHECK(b.config.var("energy").value_or(0) == Approx(226));
    CHECK(calculateMainSkillDps(b).dps == Approx(plain * 1.45));
    // +1000 Max Energy: capped at +50%.
    build["items"][1]["lines"].push_back("+1000 Max Energy");
    b = loadBuild(attackData(), build);
    CHECK(b.config.var("energy").value_or(0) == Approx(1226));
    CHECK(calculateMainSkillDps(b).dps == Approx(plain * 1.5));
    // Without a Config level, the build's own character_level (Talents tab, game-log import) counts.
    build["config"]["vars"].erase("character level");
    build["character_level"] = 97;
    CHECK(loadBuild(attackData(), build).config.var("energy").value_or(0) == Approx(1223));
    // A level 87 character's panel: +91 (2026-12-31).
    build["character_level"] = 87;
    CHECK(loadBuild(attackData(), build).config.var("energy").value_or(0) == Approx(1000 + 122 + 91));
}

TEST_CASE("Energy unlocks support skill slots: 0/10/15/50/100 for actives, 10/10/15/50/100 for passives") {
    // Owner's screenshot: rows unlocked to slots 4, 4, 3, 2 and 1 spend 75 + 75 + 25 + 10 + 0 = 185 of 188.
    nlohmann::json build = attackBuild(false, false);
    build["config"]["vars"]["character level"] = 99;
    build["items"][0]["energy"] = 85;
    auto withSupportIn = [](int slot) {
        nlohmann::json supports = nlohmann::json::array({nullptr, nullptr, nullptr, nullptr, nullptr});
        supports[slot - 1] = {{"name", "Test Support"}};
        return supports;
    };
    nlohmann::json active = nlohmann::json::array();
    for (int last : {4, 4, 3, 2}) active.push_back({{"name", "Test Strike"}, {"supports", withSupportIn(last)}});
    active.push_back({{"name", "Test Shot"}, {"supports", nlohmann::json::array()}});
    build["skills"]["active"] = active;
    BuildState b = loadBuild(attackData(), build);
    CHECK(b.config.var("energy spent").value_or(0) == Approx(185));
    CHECK(b.config.var("remaining energy").value_or(0) == Approx(3));
    // A passive skill's first support slot already costs 10.
    build["skills"]["passive"] = nlohmann::json::array({{{"name", "Test Aura"}, {"supports", withSupportIn(1)}}});
    CHECK(loadBuild(attackData(), build).config.var("energy spent").value_or(0) == Approx(195));
    // A support in slot 5 alone pays for the four empty slots before it too (owner, 2027-01-01).
    build["skills"]["active"] = nlohmann::json::array({{{"name", "Test Strike"}, {"supports", withSupportIn(5)}}});
    build["skills"]["passive"] = nlohmann::json::array({{{"name", "Test Aura"}, {"supports", withSupportIn(5)}}});
    CHECK(loadBuild(attackData(), build).config.var("energy spent").value_or(0) == Approx(175 + 185));
}

TEST_CASE("Immolating World's trigger ignores Cast Speed for the supported skill only") {
    // ASSUMED (owner, 2026-10-29): the trigger is the gear's, so a support's Cast Speed (Quick Decision) does not
    // shorten its interval, though it still speeds up casting the skill by hand.
    GameData data = attackData();
    nlohmann::json rows = nlohmann::json::array();
    for (int i = 1; i <= 40; ++i)
        rows.push_back({{"level", i}, {"text", {"+50% additional Attack and Cast Speed for the supported skill"}}});
    data.skills["Test Quick"] = {{"name", "Test Quick"}, {"tags", {"Support"}}, {"stats", nlohmann::json::object()},
                                 {"levels", rows}};
    auto casts = [&](std::initializer_list<const char*> lines, bool supported) {
        nlohmann::json b = attackBuild(false, false);
        b["skills"]["main"] = "Test Bolt";
        nlohmann::json bolt = {{"name", "Test Bolt"}};
        if (supported) bolt["supports"] = nlohmann::json::array({{{"name", "Test Quick"}}});
        b["skills"]["active"] = nlohmann::json::array({bolt});
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        b["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(data, b)).castsPerSecond;
    };
    const char* trigger = "Triggers a Main Skill once every 0.5 s while having at least 20 Max Blessing Stack(s). The interval "
                          "is affected by Cast Speed";
    CHECK(casts({trigger, "+8 to Max Focus Blessing Stacks"}, true) == Approx(2.0));
    // The character's own additional Cast Speed still counts: 0.333 s, 10 frames.
    CHECK(casts({trigger, "+8 to Max Focus Blessing Stacks", "+50% additional Cast Speed"}, true) == Approx(3.0));
    CHECK(casts({}, true) == Approx(casts({}, false) * 1.5));
}

TEST_CASE("Spell Ripple: Pulses of 150% of the final hit, 50% of hits, at most one per 0.03 s") {
    const char* ripple = "[Spell Ripple] Main Spell Skills on hit have a 50% chance to spawn a Pulse, dealing True Damage equal to "
                         "150% of Hit Damage. Interval: 0.03s";
    // Test Bolt: 2 casts/s, one bolt: 1 Pulse/s of 1.5 hits, so +75% of the hit DPS.
    const SkillDpsResult r = skillWith("Test Bolt", {ripple});
    CHECK(r.rippleDps == Approx(0.75 * r.hitDps));
    CHECK(r.dps == Approx(r.hitDps * 1.75));
    CHECK(r.hitDps == Approx(skillWith("Test Bolt", {}).hitDps));   // nothing else changes
    // Each Tangle copy rolls, one Pulse per hit at most (owner's runs, 2026-11-08): 4 Tangles, 1 - 0.5^4 of hits Pulse.
    auto youga = [&](std::initializer_list<const char*> lines) {
        BuildState b = loadBuild(gameData(), youga3());
        for (const char* l : lines)
            for (Mod m : parseModLine(l).mods) b.mods.add(m);
        return calculateMainSkillDps(b);
    };
    const SkillDpsResult y = youga({ripple});
    CHECK(y.tangles == 4);
    CHECK(y.rippleDps == Approx(1.5 * (1.0 - 0.0625) / 4 * y.hitDps));
    // Fast enough to pass the 0.03 s timer: at most 33.3 Pulses/s. Casts stop at 30/s, so it takes several bolts:
    // 30 casts x 3 bolts = 90 hits/s, 45 rolls, 33.3 Pulses.
    const SkillDpsResult fast = youga({ripple, "+4000% Cast Speed"});
    REQUIRE(fast.castsPerSecond == Approx(constants::kMaxActionsPerSecond));
    const double hits = fast.castsPerSecond * 3.0, allHits = hits * fast.tangles;
    REQUIRE(hits * 0.5 > 1.0 / 0.03);
    CHECK(fast.rippleDps == Approx((1.0 / 0.03) * 1.5 * fast.hitDps / allHits));
    // Attacks do not spawn Pulses.
    CHECK(skillWith("Test Strike", {ripple}).rippleDps == 0.0);
}

TEST_CASE("Spell Ripple: each Tangle copy rolls, one Pulse per hit (owner's dummy runs)") {
    // Owner's asdasd on the dummy (2026-11-08), Pulses alone: +35% at 4 Tangles (3 and 2 bolts), +54% at 2 Tangles.
    // Each copy rolls 50% and the copies' frame lets one Pulse through: 1.5 x (1 - 0.5^T) / T = +35.2% and +56.3%
    // (one roll per hit would give +18.75% and +37.5%, as the 2026-10-27 runs on the old build read; unexplained).
    // Here only Malign Embrace's "+2 Max Tangle Quantity" is taken away.
    const char* ripple = "[Spell Ripple] Main Spell Skills on hit have a 50% chance to spawn a Pulse, dealing True Damage equal to "
                         "150% of Hit Damage. Interval: 0.03s";
    auto youga = [&](bool malignTangles) {
        nlohmann::json build = youga3();
        if (!malignTangles)
            for (auto& item : build["items"]) {
                auto& lines = item["lines"];
                lines.erase(std::remove(lines.begin(), lines.end(), "+2 Max Tangle Quantity"), lines.end());
            }
        BuildState b = loadBuild(gameData(), build);
        for (Mod m : parseModLine(ripple).mods) b.mods.add(m);
        return calculateMainSkillDps(b);
    };
    const SkillDpsResult four = youga(true), two = youga(false);
    REQUIRE(four.tangles == 4);
    REQUIRE(two.tangles == 2);
    CHECK(four.rippleDps == Approx(1.5 * 0.9375 / 4 * four.hitDps));
    CHECK(two.rippleDps == Approx(1.5 * 0.75 / 2 * two.hitDps));
}

TEST_CASE("Tangles attach to a target once; additional Tangles attach more; I Am the Ultimate One attaches all (owner)") {
    auto tangles = [](bool ultimate, int additional) {
        nlohmann::json build = youga3();
        if (!ultimate) build["traits"]["nodes"][0]["name"] = "Kept Out";
        BuildState b = loadBuild(gameData(), build);
        for (int i = 0; i < additional; ++i)
            for (Mod m : parseModLine("You can apply 1 additional Tangle(s) to enemies").mods) b.mods.add(m);
        return calculateMainSkillDps(b).tangles;
    };
    REQUIRE(tangles(true, 0) == 4);
    CHECK(tangles(true, 1) == 4);
    CHECK(tangles(false, 0) == 1);
    CHECK(tangles(false, 1) == 2);
    CHECK(tangles(false, 5) == 4);
}

TEST_CASE("Gear that triggers the main skill every interval adds a cast each interval") {
    // Owner, 2026-11-01: "Triggers the Main Active Skill every 1.5 s" and Hunter's Hand's "Trigger the Main Skill for
    // every 2 m of movement. Interval: 3 s" are one more cast every interval, beside your own.
    auto run = [](std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Bolt";
        build["skills"]["active"][0]["name"] = "Test Bolt";
        for (const char* l : lines) build["items"][0]["lines"].push_back(l);
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const SkillDpsResult plain = run({});
    REQUIRE(plain.castsPerSecond == Approx(2.0));
    const SkillDpsResult every = run({"Triggers the Main Active Skill every 1.5 s"});
    CHECK(every.castsPerSecond == Approx(2.0 + 1.0 / 1.5));
    CHECK(every.dps == Approx(plain.dps * (2.0 + 1.0 / 1.5) / 2.0));
    CHECK(run({"Trigger the Main Skill for every 2 m of movement. Interval: 3 s"}).castsPerSecond == Approx(2.0 + 1.0 / 3.0));
    // Cast Speed speeds up your own casts only.
    CHECK(run({"Triggers the Main Active Skill every 1.5 s", "+50% Cast Speed"}).castsPerSecond == Approx(3.0 + 1.0 / 1.5));
}

// Focus skills (owner, 2026-11-03): each gains Focus Pts its own way (its card) and spends them on a strike, worked out
// as the Focus skill with its own supports and added to the main skill's DPS.
TEST_CASE("Focus skills strike from their Focus Pts (owner, 2026-11-03)") {
    auto withFocus = [](const char* buildFile, const char* main, const char* focus, nlohmann::json supports,
                        double metres = -1.0) {
        std::ifstream in(std::string(TOB_DATA_DIR) + "/builds/" + buildFile);
        nlohmann::json build = nlohmann::json::parse(in);
        build["skills"]["main"] = main;
        build["skills"]["passive"][3] = {{"name", focus}, {"supports", supports}};
        if (metres >= 0.0) build["config"]["vars"]["metres moved per second"] = metres;
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    const nlohmann::json none = nlohmann::json::array();
    const nlohmann::json faster = {{{"name", "Focus Acceleration"}}};
    // Corrosion Focus: 65 Pts a second, 50 per orb explosion, set off by casts of the main skill (at most every 0.15 s).
    const SkillDpsResult corrosion = withFocus("Mia_Sage_2.json", "True Flame Immolation", "Corrosion Focus", none);
    INFO("casts " << corrosion.castsPerSecond << " focus " << corrosion.focusDps);
    CHECK(corrosion.focusDps > 0.0);
    // Focus Acceleration's +75% Focus Speed: 75% more Focus Pts, so 75% more explosions while casts keep up.
    const SkillDpsResult quicker = withFocus("Mia_Sage_2.json", "True Flame Immolation", "Corrosion Focus", faster);
    const double rate = std::min(corrosion.castsPerSecond, 65.0 / 50.0), quickRate = std::min(corrosion.castsPerSecond, 65.0 * 1.75 / 50.0);
    // (Within 2%: effects that last a while after a hit, as Weakness Infiltration's, are up a little more often.)
    CHECK(quicker.focusDps == Approx(corrosion.focusDps * quickRate / rate).epsilon(0.02));
    // Flame Focus strikes only on a defeat.
    CHECK(withFocus("Mia_Sage_2.json", "True Flame Immolation", "Flame Focus", none).focusDps == 0.0);
    // Acuteness Focus: 25 Pts per Melee hit at most every 0.2 s, so 1.25 Acute Strikes a second at most.
    const SkillDpsResult acute = withFocus("Girth_Rosa.json", "Berserking Blade", "Acuteness Focus", none);
    INFO("hits " << acute.castsPerSecond * acute.hitsPerCast << " focus " << acute.focusDps);
    CHECK(acute.focusDps > 0.0);
    // Thunder Focus: 5 Pts per 2 m moved, from Config "metres moved per second"; none when standing still.
    CHECK(withFocus("Girth_Rosa.json", "Berserking Blade", "Thunder Focus", none).focusDps == 0.0);
    const SkillDpsResult thunder = withFocus("Girth_Rosa.json", "Berserking Blade", "Thunder Focus", none, 8.0);
    const SkillDpsResult thunderFast = withFocus("Girth_Rosa.json", "Berserking Blade", "Thunder Focus", none, 16.0);
    CHECK(thunder.focusDps > 0.0);
    // 2.5 Pts a metre: 20 then 40 Pts a second, 0.2 then 0.4 Thunderstrikes a second. (Its DPS does not quite double on
    // this build: Rosa's Realm of Mercury fills from the strike's own attacks, as for a Full DPS skill.)
    auto said = [](const SkillDpsResult& r, const std::string& text) {
        return std::ranges::any_of(r.breakdown.sections.at("DPS"), [&](const std::string& l) { return l.find(text) != std::string::npos; });
    };
    CHECK(said(corrosion, "Corrosion Focus: 65 Focus Pts a second, 1.3 strikes a second"));
    CHECK(said(acute, "Acuteness Focus: 125 Focus Pts a second, 1.25 strikes a second"));   // 6 hits a second, gains at 5
    // Ice Focus: 30 Pts every 0.4 s on the Frostbitten dummy, 45 per Glacial Spike every 0.5 s at most.
    CHECK(said(withFocus("Girth_Rosa.json", "Berserking Blade", "Ice Focus", none), "Ice Focus: 75 Focus Pts a second, 1.67 strikes a second"));
    CHECK(said(withFocus("Girth_Rosa.json", "Berserking Blade", "Ice Focus", faster), "Ice Focus: 138 Focus Pts a second, 2 strikes a second"));   // +84% at its level
    CHECK(said(thunder, "Thunder Focus: 20 Focus Pts a second, 0.2 strikes a second"));
    CHECK(said(thunderFast, "Thunder Focus: 40 Focus Pts a second, 0.4 strikes a second"));
}

// A Focus skill's buff takes Focus Effect (owner, 2026-11-03); the card's "for this skill" lines stay the skill's own.
TEST_CASE("Focus Effect scales a Focus skill's buff (owner, 2026-11-03)") {
    auto run = [](std::initializer_list<const char*> lines) {
        GameData data = attackData();
        nlohmann::json rows = nlohmann::json::array();
        for (int i = 1; i <= 20; ++i)
            rows.push_back({{"level", i},
                            {"text", {"Activates Focus and gains a buff:", "+20% additional Physical Damage",
                                      "This skill gains 25 Focus Pts on Melee hits. Interval: 0.2 s",
                                      "+4% additional damage for this skill", "Test Spikes:", "Deals 100% Weapon Attack Damage."}}});
        data.skills["Test Focus"] = {{"name", "Test Focus"}, {"tags", {"Area", "Focus", "Physical", "Attack"}},
                                     {"stats", {{"Sealed Mana", "20%"}}}, {"levels", rows}};
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["passive"] = nlohmann::json::array({{{"name", "Test Focus"}}});
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(data, build));
    };
    const double plain = calculateMainSkillDps(loadBuild(attackData(), attackBuild(false, false))).hitDps;
    const SkillDpsResult focused = run({});
    CHECK(focused.hitDps == Approx(plain * 1.2));   // the buff; "+4% ... for this skill" is the Focus skill's only
    CHECK(focused.focusDps > 0.0);
    CHECK(run({"+100% Focus Effect"}).hitDps == Approx(plain * 1.4));
    CHECK(run({"When Focus Skills are equipped in the Passive Skill Slot: -70% additional Focus Skill Damage, +70% Focus "
               "Buff Effect"}).hitDps == Approx(plain * 1.34));
    CHECK(run({"When Focus Skills are equipped in the Active Skill Slot: +30% additional Focus Skill Damage, -10% Focus "
               "Buff Effect"}).hitDps == Approx(plain * 1.2));
}

namespace {
// attackData() with a Focus skill that has these buff lines, gain line and own lines.
void addFocus(GameData& data, const char* name, std::vector<std::string> buff, const char* gain, std::vector<std::string> own) {
    std::vector<std::string> text = {"Activates Focus and gains a buff:"};
    text.insert(text.end(), buff.begin(), buff.end());
    text.push_back(gain);
    text.insert(text.end(), own.begin(), own.end());
    text.insert(text.end(), {"Test Spikes:", "Deals 100% Weapon Attack Damage."});
    nlohmann::json rows = nlohmann::json::array();
    for (int i = 1; i <= 20; ++i) rows.push_back({{"level", i}, {"text", text}});
    data.skills[name] = {{"name", name}, {"tags", {"Area", "Focus", "Physical", "Attack"}}, {"stats", {{"Sealed Mana", "20%"}}}, {"levels", rows}};
}
const char* const kMeleeGain = "This skill gains 25 Focus Pts on Melee hits. Interval: 0.2 s";
const char* const kMovingGain = "For every 2 m moved, the skill gains 5 Focus Pts";
} // namespace

TEST_CASE("A Focus skill's strike takes its own buff and lines once") {   // twice until 2026-12-30: Passive slot and strike
    auto strikes = [](std::vector<std::string> buff, std::vector<std::string> own) {
        GameData data = attackData();
        addFocus(data, "Test Focus", std::move(buff), kMeleeGain, std::move(own));
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["passive"] = {{{"name", "Test Focus"}}};
        return calculateMainSkillDps(loadBuild(data, build)).focusDps;
    };
    const double plain = strikes({}, {});
    REQUIRE(plain > 0.0);
    CHECK(strikes({"+20% additional Physical Damage"}, {}) == Approx(plain * 1.2));
    CHECK(strikes({}, {"+4% additional damage for this skill"}) == Approx(plain * 1.04));
}

TEST_CASE("Knowledgeable: a Focus Skill in an Active slot works as in a Passive one (owner, 2027-01-02)") {
    GameData data = attackData();
    addFocus(data, "Test Focus", {"+20% additional Physical Damage"}, kMeleeGain, {});
    data.skills["Test Focus"]["category"] = "passive";
    const nlohmann::json focus = {{"name", "Test Focus"}, {"level", 20}};
    auto with = [&](const char* kind, bool talent, std::vector<std::string> lines = {}) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"][kind].push_back(focus);
        if (talent) build["talents"] = {{{"board", "Steel_Vanguard"}, {"core", {"Knowledgeable"}}, {"nodes", nlohmann::json::array()}}};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        return build;
    };
    data.boards = gameData().boards;
    const SkillDpsResult passive = calculateMainSkillDps(loadBuild(data, with("passive", true)));
    const BuildState state = loadBuild(data, with("active", true));
    REQUIRE(state.focusInActiveSlots);
    const SkillDpsResult active = calculateMainSkillDps(state);
    REQUIRE(passive.focusDps > 0.0);
    CHECK(active.focusDps == Approx(passive.focusDps));
    CHECK(active.hitDps == Approx(passive.hitDps));
    CHECK(state.sealedSkills.size() == 1);
    CHECK(state.config.flag("focus skill in active slot"));
    CHECK_FALSE(state.config.flag("focus skill in passive slot"));
    CHECK(state.skillLevels.at("Test Focus") == 20);
    // The gear line for that kind of slot counts there: +30% additional Focus Skill Damage, and the buff 10% weaker.
    const char* const kLine = "When Focus Skills are equipped in the Active Skill Slot: +30% additional Focus Skill Damage, -10% Focus Buff Effect";
    CHECK(calculateMainSkillDps(loadBuild(data, with("active", true, {kLine}))).hitDps == Approx(passive.hitDps / 1.2 * 1.18));
    CHECK(calculateMainSkillDps(loadBuild(data, with("passive", true, {kLine}))).hitDps == Approx(passive.hitDps));
    // Its strikes are in the main skill's DPS: a Full DPS tick left on the slot adds no second set.
    nlohmann::json ticked = with("active", true);
    ticked["skills"]["active"].back()["full_dps"] = true;
    CHECK(calculateFullDps(data, ticked).parts.size() == 1);
    CHECK(buildDps(data, ticked) == Approx(active.dps));
    // Without the talent it does nothing, and the line says why.
    const BuildState without = loadBuild(data, with("active", false));
    CHECK(calculateMainSkillDps(without).focusDps == 0.0);
    CHECK(without.sealedSkills.empty());
    CHECK(std::ranges::any_of(without.lines, [](const auto& l) { return l.error.find("only with Knowledgeable") != std::string::npos; }));
    // A slate's Knowledgeable does it too (tlidb runs its last two sentences together).
    nlohmann::json slate = with("active", false);
    slate["slates"] = {{{"name", "Test Slate"}, {"cell", {2, 2}}, {"lines", {"+100% additional Focus Skill Damage",
                       "+50% Sealed Mana Compensation for Focus SkillsFocus Skills can be equipped to Active Skill slots(Max Active Divinity: 1)"}}}};
    CHECK(calculateMainSkillDps(loadBuild(data, slate)).focusDps == Approx(passive.focusDps));
    // Its support slots cost an Active Skill's Energy.
    auto energy = [&](const char* kind) {
        nlohmann::json build = with(kind, true);
        build["skills"][kind].back()["supports"] = {{{"name", "Test Support"}, {"trait", true}}, {{"name", "Test Support 2"}, {"trait", true}}};
        return loadBuild(data, build).config.var("energy spent").value();
    };
    CHECK(energy("active") - energy("passive") == Approx(kActiveSupportSlotEnergy[0] + kActiveSupportSlotEnergy[1] - kPassiveSupportSlotEnergy[0] - kPassiveSupportSlotEnergy[1]));
}

TEST_CASE("Knowledgeable: a Focus Skill as the main skill, fed by a Full DPS skill (owner, 2027-01-02)") {
    GameData data = attackData();
    data.boards = gameData().boards;
    addFocus(data, "Test Focus", {"+20% additional Physical Damage"}, kMeleeGain, {});
    for (int i = 0; i < 20; ++i)   // its strike grows with its level
        data.skills["Test Focus"]["levels"][i]["text"].push_back("+" + std::to_string(i + 1) + "% additional damage for this skill");
    const nlohmann::json focus = {{"name", "Test Focus"}, {"level", 10}};
    auto with = [&](int slot, std::vector<std::string> lines = {}, bool fed = true) {
        nlohmann::json build = attackBuild(false, false);
        nlohmann::json strike = {{"name", "Test Strike"}};
        if (slot == 0 && fed) strike["full_dps"] = true;
        build["skills"]["active"] = slot == 0 ? nlohmann::json::array({focus, strike}) : nlohmann::json::array({strike, focus});
        build["skills"]["main"] = slot == 0 ? "Test Focus" : "Test Strike";
        build["talents"] = {{{"board", "Steel_Vanguard"}, {"core", {"Knowledgeable"}}, {"nodes", nlohmann::json::array()}}};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        return build;
    };
    const FullDpsResult second = calculateFullDps(data, with(1)), first = calculateFullDps(data, with(0));
    REQUIRE(second.parts.at(0).result.focusDps > 0.0);
    // The same damage with no Main Skill line: none from the Focus Skill itself, its strikes once, in what feeds it.
    CHECK(first.parts.at(0).dps == 0.0);
    CHECK(first.parts.at(1).result.focusDps == Approx(second.parts.at(0).result.focusDps));
    CHECK(first.dps == Approx(second.dps));
    CHECK(buildDps(data, with(0)) == Approx(first.dps));
    CHECK(calculateFullDps(data, with(0, {}, false)).dps == 0.0);   // nothing feeds it
    // "+5 Main Skill Level" reaches it in the first slot only.
    const char* const kLevel = "+5 Main Skill Level";
    CHECK(loadBuild(data, with(0, {kLevel})).skillLevels.at("Test Focus") == 15);
    CHECK(loadBuild(data, with(1, {kLevel})).skillLevels.at("Test Focus") == 10);
    const FullDpsResult raised = calculateFullDps(data, with(0, {kLevel}));
    CHECK(raised.parts.at(1).result.focusDps == Approx(first.parts.at(1).result.focusDps * 1.15 / 1.10));
    CHECK(raised.parts.at(1).result.hitDps == Approx(first.parts.at(1).result.hitDps));
}

TEST_CASE("Focus skills are fed by a Full DPS skill when the main skill cannot (an Elixir in the main slot, 2026-12-30)") {
    GameData data = attackData();
    addFocus(data, "Test Focus", {}, kMeleeGain, {});
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["active"] = {{{"name", "Test Elixir"}}, {{"name", "Test Strike"}, {"full_dps", true}}};
    build["skills"]["passive"] = {{{"name", "Test Focus"}}};
    const FullDpsResult strikeMain = calculateFullDps(data, build);
    REQUIRE(strikeMain.parts.at(0).result.focusDps > 0.0);
    build["skills"]["main"] = "Test Elixir";
    const FullDpsResult elixirMain = calculateFullDps(data, build);
    CHECK(elixirMain.dps == Approx(strikeMain.dps));
    CHECK(elixirMain.parts.at(1).result.focusDps == Approx(strikeMain.parts.at(0).result.focusDps));
    CHECK(buildDps(data, build) == Approx(elixirMain.dps));
    // Not ticked for Full DPS: nothing hits.
    build["skills"]["active"][1].erase("full_dps");
    CHECK(calculateFullDps(data, build).dps == 0.0);
    // A main skill that feeds them keeps them: a ticked skill adds no second set of strikes.
    build["skills"]["main"] = "Test Strike";
    build["skills"]["active"].push_back({{"name", "Test Bolt"}, {"full_dps", true}});
    const FullDpsResult two = calculateFullDps(data, build);
    CHECK(two.parts.at(1).result.focusDps == 0.0);
}

TEST_CASE("Thunder Focus: Tremor's Numbed is on the enemy for every skill, and constant movement feeds Thunder Focus (2026-12-30)") {
    auto run = [](bool tremor, const nlohmann::json& config, std::vector<std::string> more = {}) {
        GameData data = attackData();
        addFocus(data, "Test Thunder", {}, kMovingGain,
                 {"After this skill reaches 100 Focus Pts, using a non-Mobility Attack Skill will consume 100 Focus Pts and trigger this skill in front of you",
                  tremor ? "For every 25 Focus Pts consumed by the supported skill, the supported skill inflicts 2 additional stack(s) of Numbed on hit"
                         : "+0% damage"});
        addFocus(data, "Test Focus", {}, kMeleeGain, {});
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"Converts 100% of Physical Damage to Lightning Damage"}}});
        for (const std::string& line : more) build["items"].back()["lines"].push_back(line);
        build["skills"]["passive"] = {{{"name", "Test Thunder"}}, {{"name", "Test Focus"}}};
        build["skills"]["active"].push_back({{"name", "Test Spark"}, {"full_dps", true}});
        build["config"] = config;
        return calculateFullDps(data, build);
    };
    const nlohmann::json moving = {{"vars", {{"metres moved per second", 20.0}}}};
    const FullDpsResult plain = run(false, moving), numbed = run(true, moving);
    // 50 Pts a second: a strike every 2 s, 8 stacks each for 2 s: 8 held, +40% additional Lightning Damage taken.
    CHECK(numbed.parts.at(0).result.hitDps == Approx(plain.parts.at(0).result.hitDps * 1.4));
    CHECK(numbed.parts.at(0).result.focusDps == Approx(plain.parts.at(0).result.focusDps * 1.4));
    INFO("Test Spark " << plain.parts.at(1).dps << " -> " << numbed.parts.at(1).dps);
    CHECK(numbed.parts.at(1).dps == Approx(plain.parts.at(1).dps * 1.4));
    // Standing still it never strikes; Config "constantly moving" is the Movement Speed, 6.5 m/s.
    const nlohmann::json still = nlohmann::json::object();
    CHECK(run(true, still).dps == Approx(run(false, still).dps));
    CHECK(run(false, {{"flags", {"constantly moving"}}}).dps == Approx(run(false, {{"vars", {{"metres moved per second", 6.5}}}}).dps));
    CHECK(run(false, {{"flags", {"constantly moving"}}}).dps > run(false, still).dps);
    // With what the attributes add to the Movement Speed: 100 Dexterity, +100% (13 m/s, 32.5 Pts a second).
    const FullDpsResult quick = run(false, {{"flags", {"constantly moving"}}}, {"+100 Dexterity", "+1% Movement Speed for every 1 Dexterity"});
    INFO(quick.parts.at(0).result.metresPerSecond);
    CHECK(quick.parts.at(0).result.metresPerSecond == Approx(13.0).epsilon(0.001));
}

TEST_CASE("Savage Charge's forced movement feeds Thunder Focus (owner, 2026-12-30)") {
    auto run = [](const char* main, bool ticked, const nlohmann::json& config, const nlohmann::json& lines = nlohmann::json::array()) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        build["skills"]["main"] = main;
        build["skills"]["active"] = {{{"name", "Thirst Dew"}}, {{"name", "Savage Charge"}, {"full_dps", ticked}}, {{"name", "Berserking Blade"}}};
        build["skills"]["passive"] = {{{"name", "Thunder Focus"}}};
        build["config"] = config;
        return calculateFullDps(gameData(), build);
    };
    const nlohmann::json none = nlohmann::json::object();
    const FullDpsResult charge = run("Savage Charge", false, none);
    CHECK(charge.parts.at(0).result.metresPerSecond == Approx(6.5));
    CHECK(charge.parts.at(0).result.focusDps > 0.0);
    const FullDpsResult ticked = run("Thirst Dew", true, none);   // an Elixir in the main slot
    CHECK(ticked.parts.at(1).result.focusDps == Approx(charge.parts.at(0).result.focusDps));
    CHECK(run("Berserking Blade", false, none).parts.at(0).result.focusDps == 0.0);   // Savage Charge slotted, not used
    CHECK(run("Savage Charge", false, {{"flags_off", nlohmann::json::array({"constantly moving"})}}).parts.at(0).result.focusDps == 0.0);
    CHECK(run("Savage Charge", false, {{"vars", {{"metres moved per second", 3.0}}}}).parts.at(0).result.metresPerSecond == Approx(3.0));
    // The owner's clip (2026-12-30), no Focus Speed: strikes 4.85 s and 4.87 s apart, 40 m each (100 Focus Pts, 5 every 2 m).
    const nlohmann::json speed = nlohmann::json::array({"+18% Movement Speed", "+8% additional Movement Speed"});
    const double pace = run("Savage Charge", false, none, speed).parts.at(0).result.metresPerSecond;
    CHECK(pace == Approx(6.5 * 1.18 * 1.08));
    CHECK(40.0 / pace == Approx(4.86).margin(0.04));
}

TEST_CASE("Rhythm: +N% additional damage a metre moved in its trigger interval, from 6.5 m/s Movement Speed (2026-11-11)") {
    const char* every = "Triggers the supported skill on the closest enemy within 20m every 0.5s";
    const char* rhythm = "The next skill triggered by the supported skill +3% additional damage for every 1m of movement made during "
                         "the trigger interval, up to +20%.";
    auto run = [&](std::initializer_list<const char*> lines, bool still = false) {
        nlohmann::json build = attackBuild(false, false);
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {every}}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        build["config"]["flags"].push_back("skill triggered");
        // The fixture stands still unless told otherwise.
        if (!still) build["config"]["flags_off"].push_back("standing still while attacking");
        return calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    };
    const double plain = run({});
    // 6.5 m/s x 0.5 s = 3.25 m: 3 whole metres, +9%; at +100% Movement Speed 6.5 m: +18%; at +300%, 13 m, the +20% cap.
    CHECK(run({rhythm}) == Approx(plain * 1.09));
    CHECK(run({rhythm, "+100% Movement Speed"}) == Approx(plain * 1.18));
    CHECK(run({rhythm, "+300% Movement Speed"}) == Approx(plain * 1.20));
    CHECK(run({rhythm}, true) == Approx(plain));   // standing still
    // Never cast by hand (owner, 2026-11-11): once an interval, whatever its Attack Speed.
    nlohmann::json build = attackBuild(false, false);
    build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {every, "+200% Attack Speed"}}});
    const SkillDpsResult fast = calculateMainSkillDps(loadBuild(attackData(), build));
    CHECK(fast.castsPerSecond == Approx(2.0));
    build["items"].back()["lines"][0] = "Triggers the supported skill on the closest enemy within 20m every 1s";
    CHECK(calculateMainSkillDps(loadBuild(attackData(), build)).dps == Approx(fast.dps / 2.0));   // the damage follows the rate
}

TEST_CASE("Main skill on a Medium: Wind Rhythm on its cooldown, Track and Root Attack every interval (2026-11-22)") {
    auto rate = [](std::initializer_list<const char*> lines, bool lockedOn = true) {
        nlohmann::json build = attackBuild(false, false);
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        if (lockedOn) build["config"]["flags"].push_back("enemy locked on");
        return calculateMainSkillDps(loadBuild(attackData(), build)).castsPerSecond;
    };
    // Wind Rhythm: 0.6 s / (1 + Cooldown Recovery Speed), which takes 85% of the Cast Speed bonuses too:
    // (1 + 0.20 + 0.85 x 0.50) / 0.6.
    CHECK(rate({"Always attempts to trigger the supported skill on the closest enemy within 25m. Cooldown: 0.6 s",
                "85% of the bonuses and additional bonuses for Cast Speed is also applied to the Cooldown Recovery Speed of this "
                "Support Skill and the supported skill",
                "+20% Cooldown Recovery Speed", "+50% Cast Speed"}) == Approx(1.625 / 0.6));
    // Track: once an interval on the dummy, one enemy, while it is Locked On (owner, 2026-12-07); not locked, no trigger.
    const char* track = "Triggers the supported skill once on up to 3 Locked-On enemy(ies) within 20 m every 0.8 s";
    CHECK(rate({track}) == Approx(1.25));
    CHECK(rate({track}, false) == Approx(rate({}, false)));
    // Root Attack: every interval, as Start and Root fire on theirs.
    CHECK(rate({"Automatically attempts to use a supported Attack Skill on the closest enemy when stopping moving. Interval: 0.3 s"}) ==
          Approx(1.0 / 0.3));
}

TEST_CASE("Track: Removes Lock On (T2) or Always Locks On (T1) is one slot; any Track with Always Locks On locks the dummy") {
    // Owner, 2026-12-07: a Track has one or the other; one with Always Locks On on any skill keeps the dummy Locked On for
    // every Track.
    const nlohmann::json* card = gameData().skill("Activation Medium: Track");
    REQUIRE(card);
    const std::vector<MediumGroup> groups = mediumGroups(*card);
    REQUIRE(groups.size() == 2);
    CHECK(groups[1].tiers == std::vector<std::string>{"2", "1"});
    auto locked = [](const char* slotTier, const char* otherSkillTier) {
        nlohmann::json blizzard = {{"name", "Blizzard"},
                                   {"supports", {{{"name", "Activation Medium: Track"}, {"line_tiers", {"2", slotTier}}}}}};
        nlohmann::json skills = {{"main", "Frost Spike"}, {"active", {{{"name", "Frost Spike"}}, blizzard}}};
        if (otherSkillTier)
            skills["active"].push_back({{"name", "Ice Bond"},
                                        {"supports", {{{"name", "Activation Medium: Track"}, {"line_tiers", {"2", otherSkillTier}}}}}});
        return loadBuild(gameData(), {{"skills", skills}}).config.flag("enemy locked on");
    };
    CHECK(locked("1", nullptr));
    CHECK_FALSE(locked("2", nullptr));
    CHECK(locked("2", "1"));
    // Not Locked On, a Track skill is never cast (owner, 2026-12-07): no casts, no damage.
    auto main = [](const char* slotTier) {
        nlohmann::json skills = {{"main", "Frost Spike"},
                                 {"active", {{{"name", "Frost Spike"},
                                              {"supports", {{{"name", "Activation Medium: Track"}, {"line_tiers", {"2", slotTier}}}}}}}}};
        return calculateMainSkillDps(loadBuild(gameData(), {{"skills", skills}}));
    };
    const SkillDpsResult unlocked = main("2");
    CHECK(unlocked.castsPerSecond == 0.0);
    CHECK(unlocked.dps == 0.0);
    CHECK(main("1").castsPerSecond > 0.0);
}

TEST_CASE("Motionless: +10% additional damage while standing still; Tangle Medium: +1 Tangle (2026-11-22)") {
    auto run = [](bool still) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"Auto-used supported skills +10% additional damage"}}});
        if (!still) build["config"]["flags_off"].push_back("standing still while attacking");
        return calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    };
    nlohmann::json plainBuild = attackBuild(false, false);
    plainBuild["config"]["flags_off"].push_back("standing still while attacking");
    CHECK(run(false) == Approx(calculateMainSkillDps(loadBuild(attackData(), plainBuild)).hitDps));
    nlohmann::json stillBuild = attackBuild(false, false);
    CHECK(run(true) == Approx(calculateMainSkillDps(loadBuild(attackData(), stillBuild)).hitDps * 1.1));
    const ParseResult tangle = parseModLine("Creates 1 additional Tangle");
    REQUIRE(tangle.ok);
    REQUIRE(tangle.mods.size() == 1);
    CHECK(tangle.mods[0].stat == "MaxTangle");
    CHECK(tangle.mods[0].value == 1.0);
}

TEST_CASE("Activation Medium: Tangle casts through attached Tangles even with Cast by hand off") {
    nlohmann::json build;
    build["skills"]["main"] = "Chromatic Shot";
    build["skills"]["active"] = {{{"name", "Chromatic Shot"}, {"supports", {{{"name", "Activation Medium: Tangle"}}}}}};
    const char* crit = "+161 Spell Critical Strike Rating and +18% additional damage on Critical Strike for each activated Tangle";
    build["items"] = {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"Tangle attaches to Minions instead of enemies", crit}}}};
    const BuildState single = loadBuild(gameData(), build);
    CHECK(single.main.spellTangle);
    CHECK((single.main.tags & bit(SkillTag::Tangle)) != 0);
    CHECK(single.main.autoCast);
    const SkillDpsResult one = calculateMainSkillDps(single);
    CHECK(one.tangles == 1);
    CHECK(one.critChance == Approx((500 + 161) / 10000.0));

    // The Medium creates one extra Tangle. On minions all three can attach, up to four with gear.
    build["skills"]["active"].push_back({{"name", "Module: Aember Winged Beast"}});
    CHECK(calculateMainSkillDps(loadBuild(gameData(), build)).tangles == 3);
    build["items"][0]["lines"].push_back("+2 Max Tangle Quantity");
    const SkillDpsResult four = calculateMainSkillDps(loadBuild(gameData(), build));
    CHECK(four.tangles == 4);
    CHECK(four.critChance == Approx((500 + 4 * 161) / 10000.0));
    CHECK(four.castsPerSecond == Approx(one.castsPerSecond));
    REQUIRE(four.dps > 0);
    build["skills"]["active"][0]["hand_cast"] = false;
    const SkillDpsResult automatic = calculateMainSkillDps(loadBuild(gameData(), build));
    CHECK(automatic.castsPerSecond == Approx(four.castsPerSecond));
    CHECK(automatic.dps == Approx(four.dps));

    // The Medium must still respect cannot_tangle.
    build["skills"]["main"] = "True Flame Immolation";
    build["skills"]["active"][0]["name"] = "True Flame Immolation";
    const BuildState blocked = loadBuild(gameData(), build);
    CHECK_FALSE(blocked.main.spellTangle);
    CHECK_FALSE((blocked.main.tags & bit(SkillTag::Tangle)) != 0);
}

TEST_CASE("Activation Medium: Still Attack supports the skill with Willpower at its tier's level (2026-11-22)") {
    nlohmann::json build = youga3();
    for (auto& s : build["skills"]["active"])
        if (s.is_object() && s.value("name", "") == "Homing Frost Bolt") s["supports"][0] = {{"name", "Activation Medium: Still Attack"}};
    const BuildState b = loadBuild(gameData(), build);
    CHECK(std::ranges::any_of(b.lines, [](const LineReport& l) { return l.source == "Support: Willpower (Homing Frost Bolt)"; }));
    REQUIRE(b.skillLevelMakeup.contains("Homing Frost Bolt|Willpower"));
    CHECK(b.skillLevelMakeup.at("Homing Frost Bolt|Willpower").gem == 30);   // T0 rolls Lv. 20-30
}

TEST_CASE("Activation Medium: Instruction adds the Instructions of its interval, from Critical Strike's crits (2026-11-22)") {
    // A Config count: +7% each, up to +63%.
    auto run = [](std::optional<double> count) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                                  {"lines", {"Triggers the supported skill on the closest enemy within 20m every 0.5s",
                                             "During the trigger interval, each Instruction adds +7% damage to the next skill "
                                             "triggered by the Supported Skill, up to +63% additional damage"}}});
        if (count) build["config"]["vars"]["instructions per trigger"] = *count;
        return calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    };
    const double none = run(0.0);
    CHECK(run(5.0) == Approx(none * 1.35));
    CHECK(run(20.0) == Approx(none * 1.63));
    CHECK(run(std::nullopt) == Approx(none));   // nobody sends any
    // The sender: a skill on Activation Medium: Critical Strike, its crits a second x 3 (at most once per 0.03 s), times
    // the 0.4-1.0 s interval.
    nlohmann::json build = youga3();
    for (auto& s : build["skills"]["active"])
        if (s.is_object() && s.value("name", "") == "Homing Frost Bolt") s["supports"][0] = {{"name", "Activation Medium: Instruction"}, {"tier", "1"}};   // tlidb's T0 has no trigger line
    build["skills"]["active"].push_back({{"name", "Thunder Spike"}, {"supports", {{{"name", "Activation Medium: Critical Strike"}}}}});
    for (auto& item : build["items"])   // weapons Thunder Spike can be used with: this Medium leaves the casting to you
        if (item.value("slot", "").ends_with(" Hand")) item["type"] = "Dagger";
    const BuildState b = loadBuild(gameData(), build);
    const auto line = std::ranges::find_if(b.lines, [](const LineReport& l) { return l.source.starts_with("Activation Medium: Instruction ("); });
    REQUIRE(line != b.lines.end());
    CHECK(line->source.find("Thunder Spike") != std::string::npos);
    CHECK(b.config.var("instructions per trigger").value_or(0.0) > 0.0);
}

TEST_CASE("Tendonslicer's damage taken is the supported skill's only (owner, 2026-11-22)") {
    GameData data = attackData();
    data.skills["Tendonslicer"] = gameData().skills["Tendonslicer"];
    nlohmann::json rows = nlohmann::json::array();
    for (int i = 1; i <= 40; ++i)
        rows.push_back({{"level", i}, {"text", {"Activates the Aura, you and allies within a certain area gain the following buff:",
                                                "+1% Movement Speed"}}});
    data.skills["Test Haste"] = {{"name", "Test Haste"}, {"tags", {"Aura"}}, {"stats", nlohmann::json::object()}, {"levels", rows}};
    const nlohmann::json tendon = {{"name", "Tendonslicer"}, {"level", 20}};
    auto dps = [&](bool onMain, bool onAura) {
        nlohmann::json b = attackBuild(false, false);
        b["skills"]["passive"] = nlohmann::json::array({{{"name", "Test Haste"}, {"level", 20}}});
        if (onMain) b["skills"]["active"][0]["supports"] = nlohmann::json::array({tendon});
        if (onAura) b["skills"]["passive"][0]["supports"] = nlohmann::json::array({tendon});
        return calculateMainSkillDps(loadBuild(data, b)).dps;
    };
    const double plain = dps(false, false);
    // On a skill that deals no damage it does nothing for the main skill.
    CHECK(dps(false, true) == Approx(plain));
    // On the main skill: its +10% damage taken (and its Physical Damage) reach it.
    CHECK(dps(true, false) > plain * 1.10);
}

TEST_CASE("A skill and its Precise version are one: only one applies (owner, 2026-11-22)") {
    CHECK(skillFamily(gameData().skills, "Precise: Focus Buff") == skillFamily(gameData().skills, "Focus Buff"));
    CHECK(skillFamily(gameData().skills, "Precise Restrain") == skillFamily(gameData().skills, "Restrain"));
    CHECK(skillFamily(gameData().skills, "Precise: Precise Projectiles") == skillFamily(gameData().skills, "Precise Projectiles"));
    CHECK(skillFamily(gameData().skills, "Precise: Cruelty") != skillFamily(gameData().skills, "Precise: Fearless"));

    GameData data = attackData();
    for (const char* name : {"Cruelty", "Precise: Cruelty", "Focus Buff", "Precise: Focus Buff"})
        data.skills[name] = gameData().skills[name];
    auto inactive = [](const BuildState& b, const std::string& source) {
        return std::ranges::any_of(b.lines, [&](const LineReport& l) {
            return l.source.starts_with(source) && l.error.find("only one of the two applies") != std::string::npos;
        });
    };
    auto fromSource = [](const BuildState& b, const std::string& source) {
        return std::ranges::count_if(b.mods.mods(), [&](const Mod& m) { return m.source.starts_with(source); });
    };
    // Two passive slots: the first one counts, the second is listed as inactive.
    nlohmann::json both = attackBuild(false, false);
    both["skills"]["passive"] = nlohmann::json::array({{{"name", "Precise: Cruelty"}, {"level", 20}}, {{"name", "Cruelty"}, {"level", 20}}});
    const BuildState auras = loadBuild(data, both);
    CHECK(fromSource(auras, "Aura: Precise: Cruelty") > 0);
    CHECK(fromSource(auras, "Aura: Cruelty") == 0);
    CHECK(inactive(auras, "Passive: Cruelty"));
    CHECK(auras.config.var("auras").value_or(0) == Approx(1));
    // Two supports on one skill: the higher level applies, the other is listed as inactive.
    data.skills["Test Strike"]["tags"].push_back("Focus");   // what these two support
    nlohmann::json sup = attackBuild(false, false);
    sup["skills"]["active"][0]["supports"] =
        nlohmann::json::array({{{"name", "Focus Buff"}, {"level", 10}}, {{"name", "Precise: Focus Buff"}, {"level", 20}}});
    sup["skills"]["active"][0]["passive"] = true;   // a Focus skill worked out for its strike
    const BuildState supports = loadBuild(data, sup);
    CHECK(fromSource(supports, "Support: Precise: Focus Buff") > 0);
    CHECK(fromSource(supports, "Support: Focus Buff") == 0);
    CHECK(inactive(supports, "Support: Focus Buff"));
}

namespace {

// attackData() with tlidb's Blizzard and its Hail and Freezing Point supports (owner's stat fixes applied).
GameData blizzardData() {
    GameData data = attackData();
    for (const char* name : {"Blizzard", "Blizzard: Hail (Magnificent)", "Blizzard: Freezing Point (Magnificent)"})
        data.skills[name] = gameData().skills[name];
    data.indexSkills();
    return data;
}

const nlohmann::json kFreezingPoint = {
    {"name", "Blizzard: Freezing Point (Magnificent)"}, {"stars", 1}, {"tier", "1"},
    {"lines", {"The supported skill becomes an Empower Skill and no longer has a casting action\\nDebuffs inflicted when the "
               "supported skill hits are now affected by Empower Effect\\nThe cooldown of the supported skill becomes 2 s, and "
               "the duration of inflicted debuffs becomes 4 s",
               "The supported skill's Barrage wave bonus is fixed at 0", "+300% additional Skill Area for the supported skill",
               "+180% additional Empower Effect for the supported skill"}}};

} // namespace

TEST_CASE("Blizzard: no cooldown, every cast drops all its waves at full damage, its debuff on the enemy (owner, 2026-12-02)") {
    const GameData data = blizzardData();
    // tlidb's card lists a 2 s cooldown; Blizzard has none (skill_stats_owner.json).
    CHECK_FALSE(data.skill("Blizzard")->at("stats").contains("Cooldown"));
    auto run = [&](nlohmann::json supports, std::initializer_list<const char*> ring = {}) {
        nlohmann::json b = attackBuild(false, false);
        b["skills"]["main"] = "Blizzard";
        b["skills"]["active"] = {{{"name", "Blizzard"}, {"supports", std::move(supports)}}};
        nlohmann::json item = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : ring) item["lines"].push_back(l);
        b["items"].push_back(item);
        const BuildState state = loadBuild(data, b);
        // "+10% additional Cold Damage taken" is the enemy's debuff, not the damage you take.
        CHECK(std::ranges::any_of(state.mods.mods(), [](const Mod& m) { return m.stat == "DamageTaken" && m.value == 10.0; }));
        CHECK(std::ranges::none_of(state.mods.mods(), [](const Mod& m) { return m.stat == "IncomingDamage"; }));
        return calculateMainSkillDps(state);
    };
    const SkillDpsResult three = run(nlohmann::json::array());
    CHECK(three.hitsPerCast == Approx(3.0));   // 1 base wave + 2
    // One crit roll a cast for all its waves (owner's clip): the Dummy tab lands the cast as one use, one roll.
    CHECK(three.projectiles == Approx(1.0));
    // Hail: +1 total waves, one more full hit a cast (its +20% additional damage aside).
    const SkillDpsResult four = run(nlohmann::json::array({{{"name", "Blizzard: Hail (Magnificent)"}, {"stars", 1},
                                                            {"lines", {"+1 total waves for the supported skill"}}}}));
    CHECK(four.hitsPerCast == Approx(4.0));
    CHECK(four.dps == Approx(three.dps * 4.0 / 3.0).epsilon(0.001));
    // Its casts follow Cast Speed, with no cooldown in the way.
    CHECK(three.castsPerSecond > 0.5);
    CHECK(run(nlohmann::json::array(), {"+100% Cast Speed"}).castsPerSecond == Approx(three.castsPerSecond * 2.0).epsilon(0.01));
    // Stellar Vestment (owner's clip, 2026-12-02): +102% chance gives a 4th wave every cast, and "+57% damage increase per
    // wave" makes the Nth wave x(1 + 0.57 (N - 1)): 1, 1.57, 2.14, 2.71, 7.42 hits' worth a cast against 3.
    const SkillDpsResult vestment = run(nlohmann::json::array(), {"Barrage Skills +57% damage increase per wave",
                                                                  "+102% chance to +1 to Barrage Skill Total Waves when casting a Barrage Skill"});
    CHECK(vestment.hitsPerCast == Approx(4.0));
    CHECK(vestment.dps == Approx(three.dps * 7.42 / 3.0).epsilon(0.001));
    // At 50%: 3 or 4 waves, (3 + 0.57 x 3) or (4 + 0.57 x 6) hits' worth, averaged.
    const SkillDpsResult half = run(nlohmann::json::array(), {"Barrage Skills +57% damage increase per wave",
                                                              "+50% chance to +1 to Barrage Skill Total Waves when casting a Barrage Skill"});
    CHECK(half.hitsPerCast == Approx(3.5));
    CHECK(half.dps == Approx(three.dps * ((3.0 + 0.57 * 3.0) + (4.0 + 0.57 * 6.0)) / 2.0 / 3.0).epsilon(0.001));
    // The waves' timing, for the Dummy (owner's clips: 0.40-0.43 s at +111% Cast Speed, 8 frames with -40% Wave Interval;
    // ASSUMED base 0.8 s, Drop Speed capped at +100%, rounded up to whole frames).
    CHECK(three.barrageWaves.fixed == Approx(3.0));
    CHECK(three.barrageWaves.gap == Approx(0.8));
    CHECK(run(nlohmann::json::array(), {"+111% Cast Speed"}).barrageWaves.gap == Approx(0.4));
    CHECK(run(nlohmann::json::array(), {"+111% Cast Speed", "-40% Barrage Skill Wave Interval"}).barrageWaves.gap == Approx(8.0 / 30.0));
    CHECK(vestment.barrageWaves.bonus == Approx(0.57));
    // Drop Speed only times the waves (above): no DPS effect.
    CHECK(parseModLine("This skill's Drop Speed is affected by Cast Speed, up to +100%, but never slower than base speed", "t").ok);
}

TEST_CASE("Blizzard: Freezing Point casts on its 2 s cooldown; its debuff takes Empower Effect and reaches other skills (owner, 2026-12-02)") {
    const GameData data = blizzardData();
    // As the main skill: no casting action, once every 2 s whatever the Cast Speed; its hits still deal damage.
    auto mainBlizzard = [&](std::initializer_list<const char*> ring) {
        nlohmann::json b = attackBuild(false, false);
        b["skills"]["main"] = "Blizzard";
        b["skills"]["active"] = {{{"name", "Blizzard"}, {"supports", nlohmann::json::array({kFreezingPoint})}}};
        nlohmann::json item = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : ring) item["lines"].push_back(l);
        b["items"].push_back(item);
        return calculateMainSkillDps(loadBuild(data, b));
    };
    // tlidb's three lines joined by a literal backslash-n, or by a line break.
    const std::string joined = kFreezingPoint["lines"][0].get<std::string>();
    std::string broken = joined;
    for (std::size_t at; (at = broken.find("\\n")) != std::string::npos;) broken.replace(at, 2, "\n");
    for (const std::string& line : {joined, broken}) {
        const ParseResult pr = parseModLine(line, "Support: Blizzard: Freezing Point (Magnificent) (Blizzard)");
        CHECK(pr.ok);
        CHECK(pr.mods.size() == 3);
    }
    const SkillDpsResult fp = mainBlizzard({});
    CHECK(fp.castsPerSecond == Approx(0.5));
    CHECK(mainBlizzard({"+100% Cast Speed"}).castsPerSecond == Approx(0.5));
    CHECK(fp.hitsPerCast == Approx(3.0));
    CHECK(fp.dps > 0.0);
    // Beside a Cold main skill: the debuff reaches it, +10% additional Cold Damage taken, x(1 + 180%) with Freezing Point.
    auto bolt = [&](int blizzard) {
        nlohmann::json b = attackBuild(false, false);
        b["skills"]["main"] = "Test Bolt";
        b["skills"]["active"] = {{{"name", "Test Bolt"}}};
        if (blizzard == 1) b["skills"]["active"].push_back({{"name", "Blizzard"}});
        if (blizzard == 2) b["skills"]["active"].push_back({{"name", "Blizzard"}, {"supports", nlohmann::json::array({kFreezingPoint})}});
        return calculateMainSkillDps(loadBuild(data, b)).dps;
    };
    const double alone = bolt(0);
    CHECK(bolt(1) == Approx(alone * 1.10).epsilon(0.001));
    CHECK(bolt(2) == Approx(alone * 1.28).epsilon(0.001));
}

TEST_CASE("Rockfall: a Barrage spell with one volley drops 1 wave, which the Barrage rule adds to (owner, 2026-12-02)") {
    GameData data = attackData();
    data.skills["Rockfall"] = gameData().skills["Rockfall"];
    data.indexSkills();
    auto run = [&](std::initializer_list<const char*> ring) {
        nlohmann::json b = attackBuild(false, false);
        b["skills"]["main"] = "Rockfall";
        b["skills"]["active"] = {{{"name", "Rockfall"}}};
        nlohmann::json item = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : ring) item["lines"].push_back(l);
        b["items"].push_back(item);
        return calculateMainSkillDps(loadBuild(data, b));
    };
    const SkillDpsResult one = run({});
    CHECK(one.hitsPerCast == Approx(1.0));
    CHECK(one.barrageWaves.fixed == Approx(1.0));
    // +100% chance: a 2nd wave every cast, x1.57 with +57% per wave; no Drop Speed line, so Cast Speed leaves the gap.
    const SkillDpsResult two = run({"+100% chance to +1 to Barrage Skill Total Waves when casting a Barrage Skill",
                                    "Barrage Skills +57% damage increase per wave", "+111% Cast Speed"});
    CHECK(two.hitsPerCast == Approx(2.0));
    CHECK(two.barrageWaves.gap == Approx(0.8));
    CHECK(two.dps / two.castsPerSecond == Approx(one.dps / one.castsPerSecond * 2.57).epsilon(0.001));
}

TEST_CASE("Blizzard: Avalanche drops every wave at once, each as the last; the area sets how many land (owner's clips, 2026-12-02)") {
    const GameData data = blizzardData();
    auto run = [&](std::initializer_list<const char*> ring, std::optional<double> landing = std::nullopt) {
        nlohmann::json b = attackBuild(false, false);
        b["skills"]["main"] = "Blizzard";
        b["skills"]["active"] = {{{"name", "Blizzard"}}};
        nlohmann::json item = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : ring) item["lines"].push_back(l);
        b["items"].push_back(item);
        if (landing) b["config"]["vars"]["barrage waves hitting the dummy"] = *landing;
        return calculateMainSkillDps(loadBuild(data, b));
    };
    const SkillDpsResult three = run({});
    const char* kVestment = "Barrage Skills +57% damage increase per wave";
    const char* kFourth = "+102% chance to +1 to Barrage Skill Total Waves when casting a Barrage Skill";
    const char* kAvalanche = "All waves of the supported skill will be released at the same time\nAll waves of the supported skill are considered the last wave";
    // Small area (clip 1): all 4 waves on the dummy at once, each x2.71 (585 a cast, 4 x 148).
    const SkillDpsResult all = run({kVestment, kFourth, kAvalanche});
    CHECK(all.hitsPerCast == Approx(4.0));
    CHECK(all.barrageWaves.gap == 0.0);
    CHECK(all.barrageWaves.lastWave);
    CHECK(all.dps == Approx(three.dps * 4.0 * 2.71 / 3.0).epsilon(0.001));
    // Large area (clip 2): one of them lands, still x2.71 (133-168 a cast).
    const SkillDpsResult one = run({kVestment, kFourth, kAvalanche}, 1.0);
    CHECK(one.hitsPerCast == Approx(1.0));
    CHECK(one.dps == Approx(three.dps * 2.71 / 3.0).epsilon(0.001));
}

TEST_CASE("Blizzard: Numbing Cold's penetration counts every wave the cast drops (owner's clips, 2026-12-02)") {
    const GameData data = blizzardData();
    auto run = [&](std::initializer_list<const char*> ring) {
        nlohmann::json b = attackBuild(false, false);
        b["skills"]["main"] = "Blizzard";
        b["skills"]["active"] = {{{"name", "Blizzard"}}};
        nlohmann::json item = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : ring) item["lines"].push_back(l);
        b["items"].push_back(item);
        return calculateMainSkillDps(loadBuild(data, b));
    };
    // 3 waves: 18% Cold Penetration on every wave against the dummy's 30%: x0.88 / 0.70 (the clips: x1.43 with its
    // +17.1% additional damage, 1.171 x 1.257 = 1.47).
    const double plain = run({}).dps;
    CHECK(run({"+6% Cold Penetration for the supported skill for every Barrage wave"}).dps == Approx(plain * 0.88 / 0.70).epsilon(0.001));
    // A 4th wave: 24%.
    const char* kFourth = "+100% chance to +1 to Barrage Skill Total Waves when casting a Barrage Skill";
    CHECK(run({"+6% Cold Penetration for the supported skill for every Barrage wave", kFourth}).dps ==
          Approx(run({kFourth}).dps * 0.94 / 0.70).epsilon(0.001));
}

TEST_CASE("A support makes the main skill a Triggered Skill only when it triggers the skill (owner, 2026-12-04)") {
    // Multistrike's "chance for the supported skill to trigger Multistrike" does not trigger the skill (Rehan2
    // Spectral Slash had Config "skill triggered" on); an Activation Medium that triggers it does.
    auto triggered = [](const char* support) {
        nlohmann::json build = {{"skills", {{"main", "Corrosive Throw"},
                                            {"active", {{{"name", "Corrosive Throw"}, {"supports", {{{"name", support}}}}}}}}}};
        return loadBuild(gameData(), build).config.flag("skill triggered");
    };
    CHECK_FALSE(triggered("Multistrike"));
    CHECK(triggered("Activation Medium: Rhythm"));
}

TEST_CASE("A support that gives or takes a tag changes the skill's tags and its supports (owner, 2026-12-04)") {
    // Whirling Blade: "The supported skill now has the Projectile tag": Whirlwind can take Wind Projectiles only with it
    // on. Behead: "Removes the Area tag from the supported skill".
    const nlohmann::json& skills = gameData().skills;
    CHECK(supportFits(skills, "Whirlwind", "Wind Projectiles") == SupportFit::DoesNotFit);
    CHECK(supportFits(skills, "Whirlwind", "Wind Projectiles", nullptr, {"Whirlwind: Whirling Blade (Noble)"}) == SupportFit::Fits);
    const TagChange blade = supportTagChange(skills["Whirlwind: Whirling Blade (Noble)"]);
    CHECK(blade.add == bit(SkillTag::Projectile));
    CHECK(supportTagChange(skills["Focused Slash: Behead (Noble)"]).remove == bit(SkillTag::Area));
    CHECK(supportTagChange(skills["Sparkle: Magnetic Field (Magnificent)"]).add == bit(SkillTag::Chain));
    CHECK(supportTagChange(skills["Shadow Shot: Eradicate (Magnificent)"]).add == bit(SkillTag::Empower));
    CHECK(supportFits(skills, "Shadow Shot", "Well-Fought Battle", nullptr, {"Shadow Shot: Eradicate (Magnificent)"}) == SupportFit::Fits);
    CHECK(supportFits(skills, "Shadow Shot", "Well-Fought Battle", nullptr, {}) == SupportFit::DoesNotFit);
    CHECK(supportTagChange(skills["Wind Projectiles"]).add == 0);
    CHECK(supportTagChange(skills["Flame Focus: Flint (Magnificent)"]).add == bit(SkillTag::Persistent));
    CHECK(parseModLine("The supported skill now has the Hit, Persistent, and Damage Over Time tags").inert);

    auto mainTags = [](const char* skill, const char* support) {
        nlohmann::json build = {{"skills", {{"main", skill}, {"active", {{{"name", skill}, {"supports", {{{"name", support}}}}}}}}}};
        return loadBuild(gameData(), build).main.tags;
    };
    CHECK((mainTags("Whirlwind", "Whirlwind: Whirling Blade (Noble)") & bit(SkillTag::Projectile)) != 0);
    CHECK((mainTags("Whirlwind", "Wind Projectiles") & bit(SkillTag::Projectile)) == 0);
    CHECK((mainTags("Focused Slash", "Focused Slash: Behead (Noble)") & bit(SkillTag::Area)) == 0);
    CHECK(parseModLine("The supported skill now has the Projectile tag. Wind Blade Quantity is not affected by Projectile Quantity bonuses").inert);
    CHECK(parseModLine("Removes the Area tag from the supported skill").inert);
    CHECK(parseModLine("The supported skill becomes an Empower Skill").inert);
}

// BuildState::filled (2026-12-04, for tools that show the engine's numbers): a skill or support with no level is worked
// out at 20 exactly as "level": 20, so the report says which were filled in ("absent") and which the build marks as a
// guess ("level_guessed": the game-log import's cut-off levels). Read levels and empty slots are not listed; the
// numbers do not change.
TEST_CASE("Filled-in skill levels are reported apart from read ones") {
    auto build = [](const nlohmann::json& mainExtra, const nlohmann::json& support) {
        nlohmann::json skill = {{"name", "Chain Lightning"}, {"supports", {support, nullptr, nullptr, nullptr, nullptr}}};
        skill.update(mainExtra);
        return nlohmann::json{{"skills", {{"main", "Chain Lightning"}, {"active", {skill, nullptr, {{"name", "Frost Spike"}, {"level", 21}}}}}}};
    };
    const nlohmann::json added = {{"name", "Added Lightning Damage"}};
    const BuildState read = loadBuild(gameData(), build({{"level", 20}}, {{"name", "Added Lightning Damage"}, {"level", 20}}));
    CHECK(read.filled.empty());

    const BuildState absent = loadBuild(gameData(), build(nlohmann::json::object(), added));
    REQUIRE(absent.filled.size() == 2);
    CHECK(absent.filled[0].field == "skills.active[0].level");
    CHECK(absent.filled[0].name == "Chain Lightning");
    CHECK(absent.filled[0].used == "20");
    CHECK(absent.filled[0].reason == "absent");
    CHECK(absent.filled[1].field == "skills.active[0].supports[0].level");
    CHECK(absent.filled[1].name == "Added Lightning Damage");

    const BuildState guessed = loadBuild(gameData(), build({{"level_guessed", true}}, {{"name", "Added Lightning Damage"}, {"level", 20}, {"level_guessed", true}}));
    REQUIRE(guessed.filled.size() == 2);
    CHECK(guessed.filled[0].reason == "guessed");
    CHECK(guessed.filled[1].reason == "guessed");
    CHECK(guessed.filled[1].used == "20");

    const double dps = calculateMainSkillDps(read).dps;
    CHECK(calculateMainSkillDps(absent).dps == Approx(dps));
    CHECK(calculateMainSkillDps(guessed).dps == Approx(dps));
}

// The Skills tab's pickers set a skill's base gem level, 1 to 21 (2026-12-08). An active skill's card has stats up to
// level 20 only: at 21 it is a level-20 gem with a +1 bonus (owner, 2026-12-08), so base 21 reads exactly as base 20
// with "+1 Main Skill Level" (x1.10 past 20). A support reads its own level-21 row (Control Spell: +32.5% against
// +32% additional Hit Damage at 20); lower levels read their own rows too.
TEST_CASE("Base gem level 21: an active is level 20 with +1, a support reads its level-21 row") {
    auto build = [](int level, int supportLevel, bool plusOne) {
        nlohmann::json b = {{"skills", {{"main", "Chain Lightning"},
                                        {"active", {{{"name", "Chain Lightning"}, {"level", level},
                                                     {"supports", {{{"name", "Control Spell"}, {"level", supportLevel}}, nullptr, nullptr, nullptr, nullptr}}}}}}},
                            {"items", nlohmann::json::array()}};
        if (plusOne) b["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"+1 Main Skill Level"}}});
        return b;
    };
    const BuildState at20 = loadBuild(gameData(), build(20, 20, false));
    const BuildState at21 = loadBuild(gameData(), build(21, 20, false));
    const BuildState plus = loadBuild(gameData(), build(20, 20, true));
    CHECK(at21.main.level == 21);
    CHECK(plus.main.level == 21);
    const double dps20 = calculateMainSkillDps(at20).dps;
    REQUIRE(dps20 > 0.0);
    CHECK(calculateMainSkillDps(at21).dps == Approx(dps20 * 1.10));
    CHECK(calculateMainSkillDps(plus).dps == Approx(calculateMainSkillDps(at21).dps));
    // Below 20 the active's own row: less damage.
    CHECK(calculateMainSkillDps(loadBuild(gameData(), build(1, 20, false))).dps < dps20);

    const double sup21 = calculateMainSkillDps(loadBuild(gameData(), build(20, 21, false))).dps;
    CHECK(sup21 == Approx(dps20 * 1.325 / 1.32));
}

TEST_CASE("Still Attack and Motionless attack for you while you stand still, Hand Cast off too (owner, 2026-12-04)") {
    for (const char* support : {"Activation Medium: Still Attack", "Activation Medium: Motionless"}) {
        INFO(support);
        nlohmann::json b = {{"skills", {{"main", "Frost Spike"},
                                         {"active", {{{"name", "Frost Spike"}, {"supports", {{{"name", support}, {"line_tiers", {"1", "1"}}}}}}}}}},
                            {"items", {{{"slot", "Main Hand"}, {"name", "Test Claw"},
                                        {"lines", {"100 - 100 Physical Damage", "1.5 Attack Speed"}}}}}};
        const SkillDpsResult r = calculateMainSkillDps(loadBuild(gameData(), b));
        CHECK(r.dps > 0.0);
        // Hand Cast off (you never press the button): the Medium keeps attacking while you stand still, still cast by you.
        b["skills"]["active"][0]["hand_cast"] = false;
        const BuildState held = loadBuild(gameData(), b);
        CHECK_FALSE(held.main.autoCast);
        CHECK_FALSE(held.main.neverByHand);
        const SkillDpsResult medium = calculateMainSkillDps(held);
        CHECK(medium.castsPerSecond == Approx(r.castsPerSecond));
        CHECK(medium.dps == Approx(r.dps));
    }
    // Motionless casts spells too; Still Attack only attacks (on a spell, the box off leaves it uncast).
    auto spell = [](const char* medium, bool hand) {
        nlohmann::json b = {{"skills", {{"main", "Fire Burst"}, {"active", {{{"name", "Fire Burst"}, {"supports", {{{"name", medium}, {"line_tiers", {"1", "1"}}}}}}}}}}};
        if (!hand) b["skills"]["active"][0]["hand_cast"] = false;
        return calculateMainSkillDps(loadBuild(gameData(), b));
    };
    const SkillDpsResult burst = spell("Activation Medium: Motionless", true);
    CHECK(burst.castsPerSecond > 0.0);
    CHECK(spell("Activation Medium: Motionless", false).castsPerSecond == Approx(burst.castsPerSecond));
    CHECK(spell("Activation Medium: Still Attack", false).castsPerSecond == 0.0);
    // Any other Medium (here none) with the box off: you never attack, so nothing does.
    nlohmann::json none = {{"skills", {{"main", "Frost Spike"}, {"active", {{{"name", "Frost Spike"}, {"hand_cast", false}}}}}},
                           {"items", {{{"slot", "Main Hand"}, {"name", "Test Claw"}, {"lines", {"100 - 100 Physical Damage", "1.5 Attack Speed"}}}}}};
    CHECK(calculateMainSkillDps(loadBuild(gameData(), none)).castsPerSecond == 0.0);
}

// GRosa2_Mana (2026-12-04): Phantom's "Lv. 20 Spell Amplification when at Full Mana" and Compensatory Life's "Lv. 28 Spell
// Amplification when not at Full Mana" are each one copy under its own condition; the aura counts once.
TEST_CASE("Granted copies of one aura under different conditions each apply under theirs") {
    auto build = [](std::initializer_list<const char*> lines, bool full) {
        nlohmann::json b = {{"skills", {{"main", "Fire Burst"}, {"active", {{{"name", "Fire Burst"}}}}}},
                            {"items", {{{"slot", "Amulet"}, {"name", "Test Amulet"}, {"lines", nlohmann::json(lines)}}}},
                            {"config", {{"flags", nlohmann::json::array()}}}};
        b["config"][full ? "flags" : "flags_off"] = {"full mana"};
        return loadBuild(gameData(), b);
    };
    const char* twenty = "You have a Lv. 20 Spell Amplification when at Full Mana";
    const char* twentyEight = "You have a Lv. 28 Spell Amplification when not at Full Mana";
    for (const bool full : {true, false}) {
        INFO("full mana " << full);
        const BuildState both = build({twenty, twentyEight}, full);
        const double dps = calculateMainSkillDps(both).dps;
        CHECK(dps == Approx(calculateMainSkillDps(build({full ? twenty : twentyEight}, full)).dps));
        CHECK(dps > calculateMainSkillDps(build({}, full)).dps);
        CHECK(both.config.var("auras").value_or(0) == Approx(1));
    }
}

// Phantom: "For every 16% Life Sealed when at Full Mana, Main Skill's level +1" (GRosa2_Mana, 2026-12-04). The levels are
// read at load: Config "life sealed" sets the share, else loadBuild works it out from the seals and loads again.
TEST_CASE("Main Skill levels for every share of Life Sealed at Full Mana") {
    auto build = [](std::optional<bool> full, std::optional<double> sealed, bool convert) {
        nlohmann::json b = {{"skills", {{"main", "Frost Spike"}, {"active", {{{"name", "Frost Spike"}}}}}},
                            {"items", {{{"slot", "Main Hand"}, {"name", "Test Claw"},
                                        {"lines", {"100 - 100 Physical Damage", "1.5 Attack Speed"}}},
                                       {{"slot", "Amulet"}, {"name", "Test Amulet"},
                                        {"lines", {"For every 16% Life Sealed when at Full Mana, Main Skill's level +1"}}}}},
                            {"config", {{"flags", nlohmann::json::array()}, {"vars", nlohmann::json::object()}}}};
        if (full) b["config"][*full ? "flags" : "flags_off"] = {"full mana"};
        if (sealed) b["config"]["vars"]["life sealed"] = *sealed;
        if (convert)
            b["skills"]["passive"] = {{{"name", "Precise: Fearless"}, {"supports", {{{"name", "Precise: Seal Conversion"}}}}},
                                      {{"name", "Precise: Frigid Domain"}, {"supports", {{{"name", "Precise: Seal Conversion"}}}}}};
        return loadBuild(gameData(), b);
    };
    const int plain = build(false, 50.0, false).main.level;
    CHECK(build(true, 50.0, false).main.level == plain + 3);   // 50 / 16 = 3.125: whole levels
    CHECK(build(true, 15.0, false).main.level == plain);
    // Worked out from the seals: the converted auras seal Life.
    const BuildState worked = build(true, std::nullopt, true);
    const double sealed = calculateDefences(worked).sealedLifePercent;
    REQUIRE(sealed > 16.0);
    CHECK(worked.main.level == plain + static_cast<int>(sealed / 16.0));
    // Full Mana not named in the Config (tester's report, 2026-12-07): worked out from the seals, which leave all the
    // Mana here, so on; the level reads it although the states come after the skill levels in a load.
    CHECK(build(std::nullopt, 50.0, false).main.level == plain + 3);
    const BuildState unnamed = build(std::nullopt, std::nullopt, true);
    CHECK(unnamed.main.level == plain + static_cast<int>(calculateDefences(unnamed).sealedLifePercent / 16.0));
}

// Fire Lord's Pyric Stride (issue #49): Terra Skill Levels for every 20% Fire Resistance, whole levels of the uncapped
// total, up to its cap. The loaded build keeps no resistance in its Config: the calculation works out its own.
TEST_CASE("Terra Skill levels for every 20% Fire Resistance") {
    auto load = [](const char* skill, std::initializer_list<const char*> lines, std::optional<double> set = std::nullopt) {
        nlohmann::json b = attackBuild(false, false);
        b["skills"]["main"] = skill;
        b["skills"]["active"][0]["name"] = skill;
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        b["items"].push_back(ring);
        if (set) b["config"]["vars"]["fire resistance"] = *set;
        return loadBuild(attackData(), b);
    };
    const char* stride = "+1 to Terra Skill Level for every +20% Fire Resistance, up to +5";
    const int plain = load("Test Terra", {"+68% Fire Resistance"}).main.level;
    const BuildState worn = load("Test Terra", {"+68% Fire Resistance", stride});
    CHECK(worn.main.level == plain + 3);
    CHECK_FALSE(worn.config.var("fire resistance").has_value());
    CHECK(load("Test Terra", {"+19% Fire Resistance", stride}).main.level == plain);
    CHECK(load("Test Terra", {"+300% Fire Resistance", stride}).main.level == plain + 5);
    CHECK(load("Test Terra", {stride}, 45.0).main.level == plain + 2);   // Config sets it
    CHECK(load("Test Spark", {"+68% Fire Resistance", stride}).main.level == load("Test Spark", {}).main.level);
}

// Keen Intellect: "For every Active Defensive Skill equipped, +13% additional Max Mana (multiplies)" counts the enabled
// active skills tagged Defensive (GRosa2_Mana's three Energy Shield Media skills: the game's 168% Additional Max Mana).
TEST_CASE("Keen Intellect counts the active skills of each kind") {
    auto build = [](bool line) {
        nlohmann::json b = {{"skills", {{"main", "Frost Spike"},
                                        {"active", {{{"name", "Frost Spike"}}, {{"name", "Delayed Pain"}}, {{"name", "Frost Shield"}},
                                                    {{"name", "Defensive Buffer"}}, {{"name", "Spiral Strike"}}}}}},
                            {"items", {{{"slot", "Main Hand"}, {"name", "Test Claw"},
                                        {"lines", {"100 - 100 Physical Damage", "1.5 Attack Speed", "+1000 Max Mana"}}}}}};
        if (line) b["extra_lines"] = {"For every Active Defensive Skill equipped, +13% additional Max Mana (multiplies)"};
        return loadBuild(gameData(), b);
    };
    const BuildState with = build(true);
    CHECK(with.config.var("active defensive skill equipped").value_or(0) == Approx(3));
    CHECK(with.config.var("active mobility skill equipped").value_or(0) == Approx(1));
    CHECK(calculateDefences(with).maxMana == Approx(calculateDefences(build(false)).maxMana * std::pow(1.13, 3)));
}

// The Nether King slate's "Precise: Fearless gains an additional base effect: +3.5% chance to deal Double Damage": a line
// of the aura, scaled by Aura Effect, only while it is slotted (ASSUMED that the base effect scales like its lines).
TEST_CASE("A slate's additional base effect for an Aura joins the Aura's lines") {
    auto run = [](bool fearless) {
        nlohmann::json b = {{"skills", {{"main", "Frost Spike"}, {"active", {{{"name", "Frost Spike"}}}}}},
                            {"items", {{{"slot", "Main Hand"}, {"name", "Test Claw"},
                                        {"lines", {"100 - 100 Physical Damage", "1.5 Attack Speed"}}}}},
                            {"slates", {{{"name", "Test"}, {"cell", {2, 2}},
                                         {"lines", {"Precise: Fearless gains an additional base effect: +3.5% chance to deal Double Damage",
                                                    "+100% Aura Effect"}}}}}};
        if (fearless) b["skills"]["passive"] = {{{"name", "Precise: Fearless"}}};
        return calculateMainSkillDps(loadBuild(gameData(), b));
    };
    CHECK(run(true).doubleDamageChance == Approx(0.07));   // 3.5% x (1 + 100% Aura Effect)
    CHECK(run(false).doubleDamageChance == Approx(0.0));
}

TEST_CASE("Sheet: the other values a line in use reads, in \"Not on the in-game sheet\" (2026-12-06)") {
    const SkillDpsResult plain = skillWith("Test Spark", {"+20% Knockback distance", "Max Sentry Quantity +1"});
    for (const char* name : {"Knockback Distance", "Max Sentry Quantity Bonus", "Fervor Rating", "Projectile Speed"})
        CHECK_FALSE(sheetRow(plain, name));

    const SkillDpsResult r = skillWith("Test Spark", {"+20% Knockback distance",
                                                      "For every +1% Knockback distance, 0.6% additional damage and -0.1 Projectile Max Deviation Angle. Stacks up to 100 time(s)",
                                                      "Max Sentry Quantity +1", "+1 to Max Tangle Quantity for every +1 to Max Sentry Quantity",
                                                      "Have Fervor", "+1% additional damage per 2 Fervor Rating"},
                                       {{"fervor rating", 40.0}});
    const SheetStat* knockback = sheetRow(r, "Knockback Distance");
    REQUIRE(knockback);
    CHECK(knockback->group == "Not on the in-game sheet");
    CHECK(knockback->value == "20%");
    // Test Spark is no Sentry skill: the bonus the line reads, in Other.
    const SheetStat* sentry = sheetRow(r, "Max Sentry Quantity Bonus");
    REQUIRE(sentry);
    CHECK(sentry->group == "Other");
    CHECK(sentry->value == "+1");
    const SheetStat* fervor = sheetRow(r, "Fervor Rating");
    REQUIRE(fervor);
    CHECK(fervor->value == "40");
    // With no Fervor the calculation holds the rating at 0, and the row says so.
    const SkillDpsResult noFervor = skillWith("Test Spark", {"+1% additional damage per 2 Fervor Rating"});
    const SheetStat* none = sheetRow(noFervor, "Fervor Rating");
    CHECK((none && none->value == "0"));
}

TEST_CASE("Hammer of Ash: the pummel's and the Embers' areas, and how many land by distance (owner's clips, 2027-01-01)") {
    auto run = [](double metres, std::initializer_list<const char*> lines = {}, const char* support = nullptr) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Hammer of Ash";
        build["skills"]["active"] = {{{"name", "Hammer of Ash"}}};
        if (support) build["skills"]["active"][0]["supports"] = {{{"name", support}, {"lines", nlohmann::json::array()}}};
        build["extra_lines"] = lines;
        build["config"]["vars"]["metres from the dummy"] = metres;
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    const SkillDpsResult r = run(4.0);
    REQUIRE(r.areas.size() == 2);
    CHECK(r.areas[0].name == "Ember explosion");
    CHECK(r.areas[0].radius == Approx(3.5));
    CHECK(r.areas[0].ahead == Approx(4.0));   // where the dummy stands
    CHECK(r.areas[1].name == "Pummel");
    CHECK(r.areas[1].radius == Approx(3.5));
    CHECK(r.areas[1].ahead == Approx(2.0));
    // Each explosion where it goes off, for the Area tab's green and red: as many hits as the DPS counts.
    for (const auto& [metres, explosions, pummels] : {std::tuple{1.4, 1, 1}, {3.35, 3, 1}, {4.34, 3, 1}, {5.84, 3, 0}}) {
        INFO(metres);
        const SkillDpsResult at = run(metres);
        const auto& embers = *std::ranges::find(at.areas, "Ember explosion", &AreaCircle::name);
        const auto& pummel = *std::ranges::find(at.areas, "Pummel", &AreaCircle::name);
        REQUIRE(embers.copies.size() == 3);
        CHECK(embers.thrown == Approx(3.0));
        CHECK(embers.hitting == Approx(explosions));
        CHECK(std::ranges::count(embers.copies, true, &AreaCircle::Copy::hits) == explosions);
        CHECK(embers.copies[0].ahead == Approx(metres));
        CHECK(embers.copies[1].side == Approx(-embers.copies[2].side));
        for (const auto& c : embers.copies) CHECK(c.hits == (std::hypot(c.ahead - metres, c.side) <= 3.82));
        CHECK(pummel.hitting == Approx(pummels));
    }
    CHECK(run(4.0, {"+44% Skill Area"}).areas.at(1).radius == Approx(3.5 * 1.2));
    // +108% Skill Area (owner's clip, same day): both circles wider, and the side Embers fly out wider, so they need more room.
    for (const auto& [metres, explosions, pummels] : {std::tuple{1.9, 1, 1}, {2.28, 1, 1}, {2.77, 1, 1}, {3.99, 3, 1}, {4.8, 3, 1}, {5.33, 3, 1}, {6.24, 3, 1}, {6.62, 3, 1}, {7.57, 3, 0}}) {
        INFO(metres);
        const SkillDpsResult at = run(metres, {"+108% Skill Area"});
        CHECK(std::ranges::find(at.areas, "Ember explosion", &AreaCircle::name)->hitting == Approx(explosions));
        CHECK(std::ranges::find(at.areas, "Pummel", &AreaCircle::name)->hitting == Approx(pummels));
    }
    // +204% (owner's clip, same day): no wider than at +108%, so the bigger explosions land from nearer.
    for (const auto& [metres, explosions, pummels] : {std::tuple{1.32, 1, 1}, {2.06, 1, 1}, {2.2, 1, 1}, {2.7, 3, 1}, {3.41, 3, 1}, {4.51, 3, 1}, {5.69, 3, 1}, {6.92, 3, 1}, {7.36, 3, 1}, {9.76, 3, 0}}) {
        INFO(metres);
        const SkillDpsResult at = run(metres, {"+204% Skill Area"});
        CHECK(std::ranges::find(at.areas, "Ember explosion", &AreaCircle::name)->hitting == Approx(explosions));
        CHECK(std::ranges::find(at.areas, "Pummel", &AreaCircle::name)->hitting == Approx(pummels));
    }
    // Upheaval: +30% base radius for the explosions alone.
    const SkillDpsResult wide = run(4.0, {"+44% Skill Area"}, "Hammer of Ash: Upheaval (Magnificent)");
    CHECK(wide.areas.at(0).radius == Approx(3.5 * 1.3 * 1.2));
    CHECK(wide.areas.at(1).radius == Approx(3.5 * 1.2));

    // The explosions' damage as shares of the pummel's in full: the clip's 17.6K, then 5.3K for each later hit.
    auto part = [](const SkillDpsResult& r, const std::string& name) {
        for (const auto& c : r.components)
            if (c.name == name) return c.dps;
        return 0.0;
    };
    const double one = part(run(1.4), "explosion");
    REQUIRE(one > 0.0);
    CHECK(part(run(1.4), "pummel") > 0.0);
    for (const auto& [metres, hits] : {std::pair{3.35, 3.0}, {4.34, 3.0}, {5.19, 3.0}, {5.61, 3.0}, {5.84, 1.6 / 0.3}, {6.96, 1.6 / 0.3}}) {
        INFO(metres);
        CHECK(part(run(metres), "explosion") == Approx(one * hits));
        CHECK((part(run(metres), "pummel") > 0.0) == (metres < 5.7));
    }
    // Config "hammer of ash embers hitting the dummy" still says how many.
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["main"] = "Hammer of Ash";
    build["skills"]["active"] = {{{"name", "Hammer of Ash"}}};
    build["config"]["vars"] = {{"metres from the dummy", 1.4}, {"hammer of ash embers hitting the dummy", 3.0}};
    CHECK(part(calculateMainSkillDps(loadBuild(gameData(), build)), "explosion") > one * 2.9);
}

TEST_CASE("Flame Slash: a Steep Strike's fire torrents, +2 for every 115% Skill Area, those that reach the dummy at the 50% falloff") {
    // By the distance (owner's clip, 2027-01-01) unless Config "fire torrents hitting the dummy" sets it.
    auto steep = [](std::initializer_list<const char*> lines, std::optional<double> hitting = std::nullopt, double metres = 1.0) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Flame Slash";
        build["skills"]["active"] = {{{"name", "Flame Slash"}}};
        build["extra_lines"] = nlohmann::json::array();
        for (const char* l : lines) build["extra_lines"].push_back(l);
        if (hitting) build["config"]["vars"]["fire torrents hitting the dummy"] = *hitting;
        build["config"]["vars"]["metres from the dummy"] = metres;
        const BuildState b = loadBuild(gameData(), build);
        CHECK(b.main.steepFlames == Approx(3.0));
        for (const LineReport& l : b.lines)
            if (l.line.find("fire torrents") != std::string::npos) {
                INFO(l.line << " -> " << l.error);
                CHECK(l.ok);
            }
        const SkillDpsResult r = calculateMainSkillDps(b);
        for (const auto& c : r.components)
            if (c.name == "steep strike") return c.dps;
        return 0.0;
    };
    const double one = steep({}, 1.0);
    REQUIRE(one > 0.0);
    CHECK(steep({}) == Approx(one * 2.0));                       // 3 torrents: 1 + 2 x 50%
    CHECK(steep({}, 2.0) == Approx(one * 1.5));
    // +115% Skill Area: 5 torrents, 1 + 4 x 50%; 229% is still one step.
    const double area = steep({"+115% Skill Area"}, 1.0);
    CHECK(steep({"+115% Skill Area"}) == Approx(area * 3.0));
    CHECK(steep({"+229% Skill Area"}) == Approx(steep({"+229% Skill Area"}, 1.0) * 3.0));
    CHECK(steep({"+230% Skill Area"}) == Approx(steep({"+230% Skill Area"}, 1.0) * 4.0));
    // Each flame's own strip for the Area tab, those the DPS counts marked as hits, the middle one first.
    auto strips = [](double metres, std::optional<double> hitting) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Flame Slash";
        build["skills"]["active"] = {{{"name", "Flame Slash"}}};
        build["extra_lines"] = {"+128% Skill Area"};
        build["config"]["vars"]["metres from the dummy"] = metres;
        if (hitting) build["config"]["vars"]["fire torrents hitting the dummy"] = *hitting;
        return calculateMainSkillDps(loadBuild(gameData(), build)).areas.at(0);
    };
    for (const auto& [metres, set, hits] : {std::tuple{2.66, std::optional<double>{}, 5}, {4.2, {}, 3}, {7.7, {}, 1}, {7.7, 2.0, 2}}) {
        INFO(metres);
        const AreaCircle a = strips(metres, set);
        REQUIRE(a.copies.size() == 5);
        CHECK(a.copies[0].angle == Approx(0.0));
        CHECK(std::abs(a.copies[4].angle) == Approx(40.0));
        CHECK(a.hitting == Approx(hits));
        CHECK(std::ranges::count(a.copies, true, &AreaCircle::Copy::hits) == hits);
        CHECK(a.copies[0].hits);
    }
    // The clip, at +128%: x3 at 1.05, 1.62 and 2.66 m, x2 from 3.92 to 5.41 m, x1 at 6.6 and 7.7 m.
    const double wide = steep({"+128% Skill Area"}, 1.0);
    for (const auto& [metres, hits] : {std::pair{1.05, 3.0}, {1.62, 3.0}, {2.66, 3.0}, {3.92, 2.0}, {4.20, 2.0}, {5.16, 2.0}, {5.41, 2.0}, {6.6, 1.0}, {7.7, 1.0}}) {
        INFO(metres);
        CHECK(steep({"+128% Skill Area"}, std::nullopt, metres) == Approx(wide * hits));
    }
    CHECK(steep({"+128% Skill Area"}, 5.0, 7.7) == Approx(wide * 3.0));   // the Config's count wins
    CHECK(steep({}, std::nullopt, 4.0) == Approx(one * 2.0));
    CHECK(steep({}, std::nullopt, 5.06) == Approx(one));                  // one of 3 in an earlier clip
}

TEST_CASE("Blazing Meteor: each projectile hit detonates an Ash, one explosion a hit") {
    // Owner, 2026-12-07: an Ash takes one hit and the next projectile detonates it; the dummy takes them at full damage.
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["main"] = "Blazing Meteor";
    build["skills"]["active"] = {{{"name", "Blazing Meteor"}}};
    const BuildState b = loadBuild(gameData(), build);
    const auto ash = std::ranges::find_if(b.main.extraHits, [](const auto& e) { return e.name == "Ash explosion"; });
    REQUIRE(ash != b.main.extraHits.end());
    CHECK(ash->min == Approx(431.0));
    CHECK(ash->max == Approx(646.0));
    CHECK(ash->count == Approx(1.0));
    for (const LineReport& l : b.lines)
        if (l.line.find("explosion") != std::string::npos) {
            INFO(l.line << " -> " << l.error);
            CHECK(l.ok);
        }
    // The hit's base: the projectile's 322-483 and the explosion's 431-646.
    const SkillDpsResult r = calculateMainSkillDps(b);
    CHECK(std::ranges::any_of(r.breakdown.sections.at("Hit"), [](const std::string& l) { return l.find("Ash explosion") != std::string::npos; }));
}

TEST_CASE("Focused Shot: up to +4% additional damage for every 10 Fervor Rating, by the distance to the dummy") {
    // Owner, 2026-12-07: full at 4 m (the default), evenly less to none at 0 m; scaled by Fervor Effect.
    auto dps = [](std::optional<double> metres, std::initializer_list<const char*> lines = {}) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Focused Shot";
        build["skills"]["active"] = {{{"name", "Focused Shot"}}};
        build["extra_lines"] = nlohmann::json::array();
        for (const char* l : lines) build["extra_lines"].push_back(l);
        if (metres) build["config"]["vars"]["metres from the dummy"] = *metres;
        const BuildState b = loadBuild(gameData(), build);
        for (const LineReport& l : b.lines)
            if (l.line.find("distant enemy") != std::string::npos) {
                INFO(l.line << " -> " << l.error);
                CHECK(l.ok);
            }
        return calculateMainSkillDps(b).hitDps;
    };
    const double near = dps(0.0);
    REQUIRE(near > 0.0);
    CHECK(dps(std::nullopt) == Approx(near * 1.4));   // 100 Fervor Rating: 10 steps of +4%
    CHECK(dps(4.0) == Approx(near * 1.4));
    CHECK(dps(9.0) == Approx(near * 1.4));
    CHECK(dps(2.0) == Approx(near * 1.2));
    // +50% Fervor Effect: +60%.
    CHECK(dps(4.0, {"+50% Fervor Effect"}) / dps(0.0, {"+50% Fervor Effect"}) == Approx(1.6));
}

TEST_CASE("Icemirror: Mirrored Shade, a stack a second on the Terra up to 3 + bonuses, and its lines") {
    // Owner, 2026-12-07: 3 stacks at most by default; a Terra main skill stands on its Terra and holds them all.
    const char* gain = "Gains 1 stack of Mirrored Shade every 1 s while standing on a Terra Skill";
    const char* more = "+2 to Max Mirrored Shade Stacks";
    const char* damage = "+4% additional Terra Skill Damage while having Mirrored Shade";
    const char* charge = "+1 to Max Terra Charge Stacks when Mirrored Shade reaches max stacks";
    const SkillDpsResult plain = skillWith("Test Terra", {});
    REQUIRE(plain.dps > 0.0);
    const double perCharge = plain.dps / 1.26;
    CHECK(skillWith("Test Terra", {damage}).dps == Approx(plain.dps));   // no Mirrored Shade without the gain line
    CHECK(skillWith("Test Terra", {gain, damage}).dps == Approx(plain.dps * 1.04));
    CHECK(skillWith("Test Terra", {gain, damage, charge}).dps == Approx(perCharge * 1.52 * 1.04));
    CHECK(skillWith("Test Terra", {gain, more, damage, charge}, {{"mirrored shade stacks", 3.0}}).dps == Approx(plain.dps * 1.04));
    CHECK(skillWith("Test Terra", {gain, more, damage, charge}, {{"mirrored shade stacks", 0.0}}).dps == Approx(plain.dps));
    const SkillDpsResult held = skillWith("Test Terra", {gain, more});
    const auto ramp = std::ranges::find_if(held.coldRamps, [](const ColdRamp& c) { return c.var == "mirrored shade stacks"; });
    REQUIRE(ramp != held.coldRamps.end());
    CHECK(ramp->held == Approx(5.0));
    CHECK(ramp->perSecond == Approx(1.0));
}

TEST_CASE("Blazing Meteor's canvas: Spark's Ash at 2 Jumps, Aftershock's extra detonation, Detonation's explosions") {
    // Owner, 2026-12-07: a hit sets off every Ash on the dummy. Spark: 2 Ash a hit at 2+ Jumps. Aftershock: each Ash goes
    // off twice. Detonation: +1 explosion per +2 Projectile Quantity, up to +2; its chain sets the Ash off in pairs every
    // second hit, the same count on average.
    auto ash = [](const char* third, const char* fifth, std::initializer_list<const char*> lines) {
        nlohmann::json supports = {nullptr, nullptr, nullptr, nullptr, nullptr};
        if (third) supports[2] = {{"name", third}};
        if (fifth) supports[4] = {{"name", fifth}};
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Blazing Meteor";
        build["skills"]["active"] = {{{"name", "Blazing Meteor"}, {"supports", supports}}};
        build["extra_lines"] = nlohmann::json::array();
        for (const char* l : lines) build["extra_lines"].push_back(l);
        const BuildState b = loadBuild(gameData(), build);
        for (const LineReport& l : b.lines)
            if (l.line.find("Ash") != std::string::npos) {
                INFO(l.line << " -> " << l.error);
                CHECK(l.ok);
            }
        const SkillDpsResult r = calculateMainSkillDps(b);
        static const std::regex kCount(R"(Ash explosion x([\d.]+) lands)");
        for (const std::string& l : r.breakdown.sections.at("Hit"))
            if (std::smatch m; std::regex_search(l, m, kCount)) return std::stod(m[1].str());
        return 0.0;
    };
    const char* spark = "Blazing Meteor: Spark (Magnificent)";
    const char* aftershock = "Blazing Meteor: Aftershock (Noble)";
    const char* detonation = "Blazing Meteor: Detonation (Noble)";
    CHECK(ash(nullptr, nullptr, {}) == Approx(1.0));
    CHECK(ash(spark, nullptr, {}) == Approx(1.0));
    CHECK(ash(spark, nullptr, {"+2 Jumps"}) == Approx(2.0));
    CHECK(ash(nullptr, aftershock, {}) == Approx(2.0));
    CHECK(ash(spark, aftershock, {"+2 Jumps"}) == Approx(4.0));
    CHECK(ash(nullptr, detonation, {}) == Approx(1.0));
    CHECK(ash(nullptr, detonation, {"+2 Projectile Quantity"}) == Approx(2.0));
    CHECK(ash(nullptr, detonation, {"+5 Projectile Quantity"}) == Approx(3.0));
    CHECK(ash(spark, detonation, {"+2 Jumps", "+6 Projectile Quantity"}) == Approx(6.0));
}

TEST_CASE("Moon's Dawn: 1-7 Secondary Moonblades on every Moonblade instance, Lucky with Illumination, their own crit roll") {
    // Owner, 2026-12-07: all forks hit the dummy, 4 on average (Projectile Quantity only makes them bigger); with
    // Illumination the count is Lucky (best of 2) under Lucky Damage, best of 3 under Very Lucky; the Moonblade's forks
    // share one crit roll apart from it; a returning or Recalled Moonblade is an instance of its own and forks again, it
    // and its forks keeping the outgoing rolls.
    const char* illumination = "Lucky Damage also affects the Projectile Quantity of the supported skill's forks";
    const char* returning = "Normal Projectiles will return after reaching their max range and will hit enemies on their path again";
    auto run = [&](bool lit, std::initializer_list<const char*> lines) {
        nlohmann::json supports = {nullptr, nullptr, nullptr, nullptr, nullptr};
        if (lit) supports[4] = {{"name", "Moon's Dawn: Illumination (Noble)"}, {"stars", 1}, {"lines", {illumination}}};
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Moon's Dawn";
        build["skills"]["active"] = {{{"name", "Moon's Dawn"}, {"supports", supports}}};
        build["extra_lines"] = nlohmann::json::array();
        for (const char* l : lines) build["extra_lines"].push_back(l);
        const BuildState b = loadBuild(gameData(), build);
        CHECK(b.main.projectiles.forkRollMin == Approx(1.0));
        CHECK(b.main.projectiles.forkRollMax == Approx(7.0));
        CHECK_FALSE(b.main.projectiles.cannotReturn);   // only the Secondary Moonblades cannot
        for (const LineReport& l : b.lines)
            if (l.line.find("ork") != std::string::npos) {
                INFO(l.line << " -> " << l.error);
                CHECK(l.ok);
            }
        return calculateMainSkillDps(b);
    };
    const SkillDpsResult plain = run(false, {});
    CHECK(plain.forks.average == Approx(4.0));
    CHECK(plain.forks.instances == Approx(1.0));
    const double each = 390.0 / 779.0;   // a fork's 146-244 over the Moonblade's 292-487
    CHECK(plain.hitsPerCast == Approx(1.0 + 4.0 * each));
    CHECK(plain.forks.share == Approx(4.0 * each / (1.0 + 4.0 * each)));
    CHECK(critRollsPerSecond(plain) == Approx(plain.castsPerSecond * 2.0));
    CHECK(run(true, {}).forks.average == Approx(4.0));                        // Illumination needs Lucky Damage
    CHECK(run(false, {"Lucky Damage"}).forks.average == Approx(4.0));         // and Lucky Damage needs Illumination
    CHECK(run(true, {"Lucky Damage"}).forks.average == Approx(36.0 / 7.0));
    CHECK(run(true, {"Very Lucky Damage"}).forks.average == Approx(40.0 / 7.0));
    // A returning Moonblade hits again and forks again: two instances, each with its forks.
    const SkillDpsResult back = run(false, {returning});
    CHECK(back.forks.instances == Approx(2.0));
    CHECK(back.hitsPerCast == Approx(2.0 * (1.0 + 4.0 * each)));
    CHECK(back.returnPasses == Approx(1.0));
    CHECK(critRollsPerSecond(back) == Approx(back.castsPerSecond * 2.0));    // the Return keeps both rolls
    CHECK(back.dps == Approx(plain.dps * 2.0).epsilon(0.001));
}

TEST_CASE("Psionic Missile: all missiles land unless set; Convergence's later explosions, Emission's pulse") {
    // Owner, 2026-12-07: the random spread has no geometry here, so all land (later ones at 20%, its 80% falloff) and
    // Config "psionic missiles hitting the dummy" lowers it. Convergence: the k-th later explosion +15% x min(k, 5).
    // Emission: only the first lands (dispersed), then a pulse, a projectile hit at 150% of an explosion.
    const char* together = "Projectiles fired by the supported skill always land together";
    const char* subsequent = "+15% additional damage for subsequent projectile explosions in the same skill cast for each projectile "
                             "fired by the supported skill, up to 5 time(s)";
    const char* dispersed = "Projectiles fired by the supported skill always land dispersed";
    const char* pulse = "Generates a pulse after all projectiles fired by the supported skill land, dealing additional damage once";
    const char* pulseSize = "Pulse Damage is equal to 150% of Explosion Damage";
    const char* shockwave = "+15% Skill Area for subsequent projectile explosions in the same skill cast for each projectile fired by "
                            "the supported skill";
    auto run = [](const char* third, std::vector<const char*> thirdLines, const char* fifth, std::vector<const char*> fifthLines,
                  std::initializer_list<const char*> lines, std::optional<double> hitting = std::nullopt) {
        nlohmann::json supports = {nullptr, nullptr, nullptr, nullptr, nullptr};
        if (third) supports[2] = {{"name", third}, {"stars", 1}, {"lines", thirdLines}};
        if (fifth) supports[4] = {{"name", fifth}, {"stars", 1}, {"lines", fifthLines}};
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Psionic Missile";
        build["skills"]["active"] = {{{"name", "Psionic Missile"}, {"supports", supports}}};
        build["extra_lines"] = nlohmann::json::array();
        for (const char* l : lines) build["extra_lines"].push_back(l);
        if (hitting) build["config"]["vars"]["psionic missiles hitting the dummy"] = *hitting;
        const BuildState b = loadBuild(gameData(), build);
        for (const LineReport& l : b.lines)
            if (l.source.find("Psionic") != std::string::npos) {
                INFO(l.line << " -> " << l.error);
                CHECK(l.ok);
            }
        return calculateMainSkillDps(b).hitsPerCast;
    };
    CHECK(run(nullptr, {}, nullptr, {}, {"+3 Projectile Quantity"}) == Approx(1.6));
    CHECK(run(nullptr, {}, nullptr, {}, {"+3 Projectile Quantity"}, 2.0) == Approx(1.2));
    CHECK(run("Psionic Missile: Shockwave (Magnificent)", {shockwave}, nullptr, {}, {"+3 Projectile Quantity"}) == Approx(1.6));
    const char* convergence = "Psionic Missile: Convergence (Noble)";
    CHECK(run(nullptr, {}, convergence, {together, subsequent}, {"+3 Projectile Quantity"}) == Approx(1.0 + 0.2 * (1.15 + 1.30 + 1.45)));
    // 8 missiles: the bonus stops at +75% from the 5th later explosion.
    CHECK(run(nullptr, {}, convergence, {together, subsequent}, {"+7 Projectile Quantity"}) ==
          Approx(1.0 + 0.2 * (7.0 + 0.15 * (1 + 2 + 3 + 4 + 5 + 5 + 5))));
    const char* emission = "Psionic Missile: Emission (Noble)";
    CHECK(run(nullptr, {}, emission, {dispersed, pulse, pulseSize}, {"+3 Projectile Quantity"}) == Approx(2.5));
    CHECK(run(nullptr, {}, emission, {dispersed, pulse, pulseSize}, {"+3 Projectile Quantity"}, 4.0) == Approx(1.0 + 0.6 + 1.5));
}

TEST_CASE("Hound's Fangs: a Massive Fang with every 10th cast's Small Fang; Volley, Sharp Teeth, Bone Piercer, Pounce") {
    // Owner, 2026-12-07. Casts 1-9 fire a Small Fang; the 10th fires a Small Fang and a Massive Fang, back to 0 stacks.
    // Volley: the 10th fires 10 more Small Fangs instead, all at full damage. Sharp Teeth (without Volley): the 10th fires
    // only a Massive Fang and every cast does for 2 s at -30% Cast Speed. Impale: Small Fangs see 0, 1, 2, 3, 4, 5, 5...
    // stacks at +8% each (multiplied), the Massive Fang +10% each of its 5; with Volley they stay at 5.
    auto run = [](const char* third, const char* fifth, nlohmann::json fifthLines = nlohmann::json::array()) {
        nlohmann::json supports = {nullptr, nullptr, nullptr, nullptr, nullptr};
        if (third) supports[2] = {{"name", third}, {"stars", 1}, {"lines", nlohmann::json::array()}};
        if (fifth) supports[4] = {{"name", fifth}, {"stars", 1}, {"lines", fifthLines}};
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Hound's Fangs";
        build["skills"]["active"] = {{{"name", "Hound's Fangs"}, {"supports", supports}}};
        const BuildState b = loadBuild(gameData(), build);
        CHECK(b.main.biteThreshold == Approx(10.0));
        for (const LineReport& l : b.lines)
            if (l.source.find("Hound") != std::string::npos) {
                INFO(l.line << " -> " << l.error);
                CHECK(l.ok);
            }
        return calculateMainSkillDps(b);
    };
    const double massive = (2083.0 + 3124.0) / (613.0 + 920.0);   // a Massive Fang over a Small Fang, no added damage
    const SkillDpsResult plain = run(nullptr, nullptr);
    CHECK(plain.hitsPerCast == Approx((10.0 + massive) / 10.0));
    const char* volley = "Hound's Fangs: Volley (Noble)";
    const char* teeth = "Hound's Fangs: Sharp Teeth (Magnificent)";
    const char* piercer = "Hound's Fangs: Bone Piercer (Magnificent)";
    const char* pounce = "Hound's Fangs: Pounce (Noble)";
    CHECK(run(nullptr, volley).hitsPerCast == Approx(2.0));
    // Bone Piercer: 1 + 1.08 + ... + 1.08^4 + 5 x 1.08^5, and the Massive Fang at +50%.
    double smalls = 0.0;
    for (int i = 0; i < 10; ++i) smalls += std::pow(1.08, std::min(i, 5));
    CHECK(run(piercer, nullptr).hitsPerCast == Approx((smalls + massive * 1.5) / 10.0));
    CHECK(run(piercer, volley).hitsPerCast == Approx(2.0 * std::pow(1.08, 5)));
    // Sharp Teeth: 9 Small Fang casts, then Massive Fangs for 2 s at 0.7 x the cast rate (at least one).
    const SkillDpsResult sharp = run(teeth, nullptr);
    const double rate = plain.castsPerSecond, massives = std::max(1.0, 2.0 * 0.7 * rate);
    CHECK(sharp.castsPerSecond == Approx((9.0 + massives) / (9.0 / rate + std::max(2.0, massives / (0.7 * rate)))));
    CHECK(sharp.hitsPerCast == Approx((9.0 + massive * massives) / (9.0 + massives)));
    CHECK(run(teeth, volley).hitsPerCast == Approx(2.0));   // with Volley, Sharp Teeth does nothing
    // Pounce: +115% additional on Massive Fangs (the dummy is an Elite).
    CHECK(run(nullptr, pounce, {"+115% additional Damage for Massive Fangs against Elites"}).hitsPerCast ==
          Approx((10.0 + massive * 2.15) / 10.0));
}

// The Sheet's Area tab (owner, 2026-12-29): each Full DPS skill's circles at the radius the calculation uses.
TEST_CASE("Area map: known radii at Skill Area, the others named, never guessed") {
    auto fangs = [](std::initializer_list<const char*> lines, const char* fifth = nullptr) {
        nlohmann::json build = attackBuild(false, false);
        nlohmann::json supports = {nullptr, nullptr, nullptr, nullptr, nullptr};
        if (fifth) supports[4] = {{"name", fifth}, {"stars", 1}, {"lines", nlohmann::json::array()}};
        build["skills"]["main"] = "Hound's Fangs";
        build["skills"]["active"] = {{{"name", "Hound's Fangs"}, {"supports", supports}}};
        build["extra_lines"] = nlohmann::json::array();
        for (const char* l : lines) build["extra_lines"].push_back(l);
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    // The Massive Fang's "to enemies within 8m"; Skill Area scales the radius by its square root (owner, 2026-12-30).
    const SkillDpsResult plain = fangs({});
    REQUIRE(plain.areas.size() == 1);
    CHECK(plain.areaSkill);
    CHECK(plain.areas[0].name == "Massive Fang");
    CHECK(plain.areas[0].base == Approx(8.0));
    CHECK(plain.areas[0].radius == Approx(8.0));
    const SkillDpsResult wide = fangs({"+50% Skill Area", "+20% additional Skill Area"});
    CHECK(wide.areas.at(0).radius == Approx(8.0 * std::sqrt(1.5 * 1.2)));
    CHECK(fangs({}, "Hound's Fangs: Volley (Noble)").areas.empty());   // no Massive Fang
    // "+8% additional Damage for every +1 Projectile Quantity of this skill", both Fangs; the dummy still takes one Small Fang.
    CHECK(fangs({"+3 Projectile Quantity"}).dps == Approx(fangs({}).dps * 1.24));

    // Berserking Blade, measured (owner's clips, 2026-12-30): Sweep Slash 4 m, Steep Strike 6 m; its 20 stacks give +50% Skill Area.
    auto blade = [](std::initializer_list<const char*> lines, double stacks = 20.0) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Berserking Blade";
        build["skills"]["active"] = {{{"name", "Berserking Blade"}, {"level", 20}}};
        build["extra_lines"] = lines;
        if (stacks == 0.0) build["config"]["vars"]["skill area buff stacks"] = 0.0;
        return calculateMainSkillDps(loadBuild(gameData(), build)).areas;
    };
    const auto both = blade({});
    REQUIRE(both.size() == 2);
    CHECK(both[0].name == "Steep Strike");
    CHECK(both[0].base == Approx(6.0));
    CHECK(both[0].radius == Approx(6.0 * std::sqrt(1.5)));
    CHECK(both[1].name == "Sweep Slash");
    CHECK(both[1].radius == Approx(4.0 * std::sqrt(1.5)));
    CHECK(blade({}, 0.0).at(1).radius == Approx(4.0));
    const auto steep = blade({"+100% Steep Strike chance"});
    REQUIRE(steep.size() == 1);
    CHECK(steep[0].name == "Steep Strike");

    // Groundshaker, measured (owner's clips, 2027-01-01, 0% Skill Area): the slam 3.5 m; the fissure a Demolisher Charge spreads 7 m,
    // with its +10% additional Skill Area, and Cripple's +30%.
    auto slam = [](std::initializer_list<const char*> lines, const char* skill = "Groundshaker") {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"] = {{{"name", skill}, {"level", 20}}};
        build["extra_lines"] = lines;
        return calculateMainSkillDps(loadBuild(gameData(), build)).areas;
    };
    const auto fissure = slam({});
    REQUIRE(fissure.size() == 2);
    CHECK(fissure[0].name == "Fissure at its widest");
    CHECK(fissure[0].radius == Approx(7.0 * std::sqrt(1.1)));
    CHECK(fissure[1].name == "Fissure");
    CHECK(fissure[1].radius == Approx(3.5));
    const auto cripple = slam({"+44% Skill Area", "+30% additional Skill Area when the supported skill consumes Demolisher Charge"});
    CHECK(cripple.at(0).radius == Approx(7.0 * 1.2 * std::sqrt(1.1 * 1.3)));
    CHECK(cripple.at(1).radius == Approx(3.5 * 1.2));

    // Whirlwind, measured the same way (owner's clips, 2027-01-01): Sweep Slash 3.5 m, Steep Strike 7.5 m.
    const auto whirl = slam({"+44% Skill Area"}, "Whirlwind");
    REQUIRE(whirl.size() == 2);
    CHECK(whirl[0].name == "Steep Strike");
    CHECK(whirl[0].radius == Approx(7.5 * 1.2));
    CHECK(whirl[1].name == "Sweep Slash");
    CHECK(whirl[1].radius == Approx(3.5 * 1.2));
    CHECK(fissure[1].ahead == Approx(2.0));   // where it lands
    CHECK(whirl[1].fan == 0.0);
    // Thunder Slash (owner's clips, 2027-01-01): its Sweep Slash's fan reaches 5.5 m, 90 degrees wide; its Steep Strike a strip of 10.5 m.
    // Skill Area lengthens both and widens neither.
    const auto bolt = slam({"+44% Skill Area"}, "Thunder Slash");
    REQUIRE(bolt.size() == 2);
    CHECK(bolt[0].name == "Steep Strike");
    CHECK(bolt[0].radius == Approx(10.5 * 1.2));
    CHECK(bolt[0].width == Approx(5.5));
    CHECK(bolt[1].name == "Sweep Slash");
    CHECK(bolt[1].radius == Approx(5.5 * 1.2));
    CHECK(bolt[1].fan == Approx(90.0));
    // Focused Slash (owner's clips, same day, at 0% and +108% Skill Area): 5.7 m, 90 degrees; 10.5 m. Its width is Thunder Slash's, ASSUMED.
    const auto focused = slam({"+108% Skill Area"}, "Focused Slash");
    REQUIRE(focused.size() == 2);
    CHECK(focused[0].radius == Approx(10.5 * std::sqrt(2.08)));
    CHECK(focused[0].width == Approx(5.5));
    CHECK(focused[1].radius == Approx(5.7 * std::sqrt(2.08)));
    CHECK(focused[1].fan == Approx(90.0));
    // Flame Slash (owner's clips, same day): 5.5 m; its flames 9 m, +30% and 2 more for each full 115% Skill Area.
    const auto flames = slam({"+108% Skill Area"}, "Flame Slash");
    REQUIRE(flames.size() == 2);
    CHECK(flames[0].name == "Steep Strike");
    CHECK(flames[0].radius == Approx(9.0));
    CHECK(flames[0].fan == Approx(60.0));
    CHECK(flames[1].radius == Approx(5.5 * std::sqrt(2.08)));
    CHECK(flames[1].fan == Approx(90.0));
    CHECK(slam({"+128% Skill Area"}, "Flame Slash").at(0).radius == Approx(11.7));
    CHECK(slam({"+128% Skill Area"}, "Flame Slash").at(0).fan == Approx(100.0));
    const auto icy = slam({}, "Icy Blade");
    REQUIRE(icy.size() == 2);
    CHECK(icy[0].radius == Approx(10.5));
    CHECK(icy[0].width == Approx(5.5));   // Thunder Slash's, ASSUMED
    CHECK(icy[1].radius == Approx(5.5));
    CHECK(icy[1].fan == Approx(90.0));
    // Moon Strike (owner's clips, same day): a 5 m fan 90 degrees wide, and a wave 16 m long and 6 m wide that Skill Area widens, not lengthens.
    const auto moon = slam({"+44% Skill Area"}, "Moon Strike");
    REQUIRE(moon.size() == 2);
    CHECK(moon[0].name == "Steep Strike");
    CHECK(moon[0].radius == Approx(16.0));
    CHECK(moon[0].width == Approx(6.0 * 1.2));
    CHECK(moon[1].radius == Approx(5.0 * 1.2));
    CHECK(moon[1].fan == Approx(90.0));
    const auto ice = slam({"+44% Skill Area"}, "Ring of Ice");   // 4 m, one circle
    REQUIRE(ice.size() == 1);
    CHECK(ice[0].radius == Approx(4.0 * 1.2));
    const auto blizzard = slam({"+44% Skill Area"}, "Blizzard");   // 4 m (owner's clip at +96%, 2027-01-02)
    REQUIRE(blizzard.size() == 1);
    CHECK(blizzard[0].radius == Approx(4.0 * 1.2));
    CHECK(blizzard[0].ahead == Approx(4.0));   // round the dummy, not you
    const auto fire = slam({"+44% Skill Area"}, "Fire Burst");   // 4 m (the same)
    REQUIRE(fire.size() == 1);
    CHECK(fire[0].radius == Approx(4.0 * 1.2));
    CHECK(fire[0].ahead == Approx(4.0));
    const auto field = slam({"+44% Skill Area"}, "Charged Pummel");   // the Electric Field 4.5 m, the pummel 3.5 m (owner's clips at +108%)
    REQUIRE(field.size() == 2);
    CHECK(field[0].name == "Electric Field");
    CHECK(field[0].radius == Approx(4.5 * 1.2));
    CHECK(field[1].name == "Pummel");
    CHECK(field[1].radius == Approx(3.5 * 1.2));
    CHECK(field[1].ahead == Approx(1.5));
    const auto storm = slam({"+44% Skill Area"}, "Lightning Storm");   // 2.5 m (owner's clip at 0%)
    REQUIRE(storm.size() == 1);
    CHECK(storm[0].radius == Approx(2.5 * 1.2));

    // Terras: 6 m each (XD's SS13 patch notes for three, the owner for the rest, 2026-12-30). Haunting Abomination's grows by +20% Skill Area a second, to +120%.
    auto terra = [](const char* skill, std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"] = {{{"name", skill}, {"level", 20}}};
        build["extra_lines"] = lines;
        return calculateMainSkillDps(loadBuild(gameData(), build)).areas;
    };
    for (const auto& [name, card] : gameData().skills.items())
        if (card.value("category", "") == "active" && std::ranges::find(card["tags"], nlohmann::json("Terra")) != card["tags"].end()) {
            INFO(name);
            const auto areas = terra(name.c_str(), {"+44% Skill Area"});
            const auto field = std::ranges::find(areas, std::string("Terra"), &AreaCircle::name);
            REQUIRE(field != areas.end());
            CHECK(field->base == Approx(6.0));
            CHECK(field->radius == Approx(6.0 * 1.2));
        }
    // The SS13 notes: Flame Jet's Fire Bomb 3 m, Barrier Burst 6 m, Frost Terra: Cohesion -20% Skill Area up to 3 times.
    CHECK(terra("Flame Jet", {}).back().name == "Fire Bomb");
    CHECK(terra("Flame Jet", {}).back().radius == Approx(3.0));
    CHECK(gameData().skill("Barrier Burst")->at("stats").value("Radius", "") == "6 m");
    const ParseResult cohesion = parseModLine("+25% additional damage and -20% Skill Area for the Terra created by the supported skill every 0.5s. Stacks up to 3 times");
    REQUIRE(cohesion.mods.size() == 2);
    CHECK(cohesion.mods[1].stat == "SkillArea");
    CHECK(cohesion.mods[1].value == Approx(-20.0));
    CHECK(parseModLine("+50% Skill Area for the skill").selfScoped);   // Fallen Star: Gravity
    const auto haunting = terra("Haunting Abomination", {});
    REQUIRE(haunting.size() == 2);
    CHECK(haunting[0].radius == Approx(6.0 * std::sqrt(2.2)));

    // A card with a Radius stat of its own, one with an area and no radius, one with Shadows, one without an area.
    GameData data = attackData();
    data.skills["Test Blast"] = data.skills["Test Strike"];
    data.skills["Test Blast"]["name"] = "Test Blast";
    data.skills["Test Blast"]["tags"] = {"Attack", "Melee", "Physical", "Area"};
    data.skills["Test Wave"] = data.skills["Test Blast"];
    data.skills["Test Wave"]["name"] = "Test Wave";
    data.skills["Test Blast"]["stats"]["Radius"] = "3 m";
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["main"] = "Test Blast";
    build["skills"]["active"] = {{{"name", "Test Blast"}}, {{"name", "Test Wave"}, {"full_dps", true}},
                                 {{"name", "Test Spike"}, {"full_dps", true}}, {{"name", "Test Strike"}, {"full_dps", true}}};
    build["extra_lines"] = {"+100% Skill Area", "+1 Shadow Quantity"};
    const FullDpsResult full = calculateFullDps(data, build);
    REQUIRE(full.parts.size() == 4);
    std::vector<std::pair<std::string, const SkillDpsResult*>> skills;
    for (const FullDpsPart& p : full.parts) skills.emplace_back(p.skill, &p.result);
    skills.emplace_back("Hound's Fangs", &plain);
    const AreaMap map = areaMap(skills);
    REQUIRE(map.circles.size() == 3);   // the biggest first
    CHECK(map.circles[0].skill == "Test Spike");
    CHECK(map.circles[0].circle.kind == AreaCircle::Kind::Reach);
    CHECK(map.circles[0].circle.radius == Approx(9.5));   // not Skill Area's, without the card's share
    CHECK(map.circles[1].skill == "Hound's Fangs");
    CHECK(map.circles[2].skill == "Test Blast");
    CHECK(map.circles[2].circle.radius == Approx(3.0 * std::sqrt(2.0)));
    CHECK(map.unknown == std::vector<std::string>{"Test Wave"});
    CHECK(map.noArea == std::vector<std::string>{"Test Spike", "Test Strike"});
    CHECK(areaMap({}).circles.empty());
    // Thunder Spike has no area of its own (owner, 2027-01-01): its Shadows' reach is drawn, and it is never "radius not known".
    // Nor Gale Slash, whose area need not be drawn (owner).
    auto undrawn = [](const char* skill, std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"] = {{{"name", skill}, {"level", 20}}};
        build["extra_lines"] = lines;
        const SkillDpsResult r = calculateMainSkillDps(loadBuild(gameData(), build));
        return areaMap({{skill, &r}});
    };
    const AreaMap shadows = undrawn("Thunder Spike", {"+1 Shadow Quantity"});
    REQUIRE(shadows.circles.size() == 1);
    CHECK(shadows.circles[0].circle.name == "Shadow Tracking Area");
    CHECK(shadows.unknown.empty());
    const AreaMap fan = undrawn("Thunder Slash", {});
    CHECK(fan.circles.size() == 2);
    CHECK(fan.unknown.empty());
    CHECK(fan.unknownParts.empty());
    CHECK(fan.enemyMetres == Approx(4.0));
    for (const char* name : {"Gale Slash", "Spiral Strike", "Spectral Slash", "Leap Attack"}) {
        INFO(name);
        CHECK(undrawn(name, {}).circles.empty());
        CHECK(undrawn(name, {}).unknown.empty());
    }
    // Projectile Skills' own areas are left out (owner, 2027-01-02); Corrosive Shot's Terra stays.
    for (const char* name : {"Ice Shot", "Burning Shot", "Chromatic Shot", "Blazing Bullet"}) {
        INFO(name);
        CHECK(undrawn(name, {}).circles.empty());
        CHECK(undrawn(name, {}).unknown.empty());
    }
    CHECK(undrawn("Corrosive Shot", {}).circles.size() == 1);
    CHECK(undrawn("Corrosive Shot", {}).unknown.empty());
    for (const char* name : {"Frost Spike", "Wilt Spike", "Double Thrusts"}) {
        INFO(name);
        const AreaMap reach = undrawn(name, {"+1 Shadow Quantity"});
        REQUIRE(reach.circles.size() == 1);
        CHECK(reach.circles[0].circle.name == "Shadow Tracking Area");
        CHECK(reach.unknown.empty());
    }
}

TEST_CASE("Ice Lances: Rebound, Bounce, Permafrost and Ice Corrosion") {
    // Owner, 2026-12-07. Rebound: every second Jump comes back at the dummy off the ground, at 20% (its 80% falloff).
    // Bounce: x1.06 for every Jump the build has, Rebound or not. Permafrost: a Frost Terra under the dummy (its
    // Frostbite too); the bonus against enemies on one stacks by the Frost Terras up at once (1, +1 a Terra Quantity).
    // Ice Corrosion: Slow on the dummy on a Frost Terra.
    auto run = [](const char* third, const char* fifth, nlohmann::json fifthLines, std::initializer_list<const char*> lines,
                  const nlohmann::json& flagsOff = nlohmann::json::array()) {
        nlohmann::json supports = {nullptr, nullptr, nullptr, nullptr, nullptr};
        if (third) supports[2] = {{"name", third}, {"stars", 1}, {"lines", nlohmann::json::array()}};
        if (fifth) supports[4] = {{"name", fifth}, {"stars", 1}, {"lines", fifthLines}};
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Ice Lances";
        build["skills"]["active"] = {{{"name", "Ice Lances"}, {"supports", supports}}};
        build["extra_lines"] = nlohmann::json::array();
        for (const char* l : lines) build["extra_lines"].push_back(l);
        if (!flagsOff.empty()) build["config"]["flags_off"] = flagsOff;
        const BuildState b = loadBuild(gameData(), build);
        for (const LineReport& l : b.lines)
            if (l.source.find("Ice Lances") != std::string::npos || l.source.find("Extra") != std::string::npos) {
                INFO(l.line << " -> " << l.error);
                CHECK(l.ok);
            }
        return calculateMainSkillDps(b);
    };
    const char* rebound = "Ice Lances: Rebound (Magnificent)";
    const char* corrosion = "Ice Lances: Ice Corrosion (Magnificent)";
    const char* bounce = "Ice Lances: Bounce (Noble)";
    const char* permafrost = "Ice Lances: Permafrost (Noble)";
    const nlohmann::json none = nlohmann::json::array();
    CHECK(run(nullptr, nullptr, none, {}).hitsPerCast == Approx(1.0));
    CHECK(run(nullptr, nullptr, none, {"+1 Jumps"}).hitsPerCast == Approx(1.0));          // cannot hit the same enemy
    CHECK(run(rebound, nullptr, none, {}).hitsPerCast == Approx(1.0));                   // its 1 Jump goes to the ground
    CHECK(run(rebound, nullptr, none, {"+1 Jumps"}).hitsPerCast == Approx(1.2));
    CHECK(run(rebound, nullptr, none, {"+3 Jumps"}).hitsPerCast == Approx(1.4));
    CHECK(run(nullptr, bounce, none, {"+2 Jumps"}).hitDps / run(nullptr, bounce, none, {}).hitDps == Approx(1.06 * 1.06));
    const char* onTerra = "The supported skill deals +56% additional damage to enemies on a Frost Terra";
    const SkillDpsResult frost = run(nullptr, permafrost, {onTerra}, {});
    CHECK(frost.frostbiteRating > 0.0);
    const SkillDpsResult off = run(nullptr, permafrost, {onTerra}, {}, {"enemy on a frost terra"});
    CHECK(frost.hitDps / off.hitDps == Approx(1.56));
    // +1 Terra Quantity: 2 Frost Terras fit in ~10 s at one each 1.5 s.
    CHECK(run(nullptr, permafrost, {onTerra}, {"+1 Terra Quantity"}).hitDps / off.hitDps == Approx(2.12).epsilon(0.002));
    const char* slowed = "+10% additional damage against Slowed enemies";
    CHECK(run(corrosion, permafrost, {onTerra}, {slowed}).hitDps / run(corrosion, permafrost, {onTerra}, {}).hitDps == Approx(1.1));
    CHECK(run(corrosion, nullptr, none, {slowed}).hitDps == Approx(run(corrosion, nullptr, none, {}).hitDps));   // no Frost Terra
}

TEST_CASE("Shadow Swamp: moves, Splatter, Overlapping Waves, Gushing Spring and Still Water") {
    // Owner, 2026-12-07. The Swamp moves only on a Shadow Shot hit (a slotted Shadow Shot's or Splatter's), at most every
    // 0.5 s, each move another explosion; the move bonus is +26% additional Damage Over Time per Terra Charge the cast
    // used (1), Gushing Spring's +17% added to it; Still Water never moves but holds the bonus at its max. Splatter: one
    // Shadow Shot of each 0.2 s volley hits, at -90%. Overlapping Waves: +2.2% per Shadow Shot hit in the last 4 s.
    auto run = [](const char* third, const char* fifth, nlohmann::json fifthLines, bool shadowShot,
                  std::initializer_list<const char*> lines, const nlohmann::json& vars = nlohmann::json::object()) {
        nlohmann::json supports = {nullptr, nullptr, nullptr, nullptr, nullptr};
        if (third) supports[2] = {{"name", third}, {"stars", 1}, {"lines", nlohmann::json::array()}};
        if (fifth) supports[4] = {{"name", fifth}, {"stars", 1}, {"lines", fifthLines}};
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Shadow Swamp";
        build["skills"]["active"] = {{{"name", "Shadow Swamp"}, {"supports", supports}}};
        if (shadowShot) build["skills"]["active"].push_back({{"name", "Shadow Shot"}, {"supports", nlohmann::json::array()}});
        build["extra_lines"] = nlohmann::json::array();
        for (const char* l : lines) build["extra_lines"].push_back(l);
        if (!vars.empty()) build["config"]["vars"] = vars;
        const BuildState b = loadBuild(gameData(), build);
        for (const LineReport& l : b.lines)
            if (l.source.find("Shadow Swamp") != std::string::npos || l.source.find("Extra") != std::string::npos) {
                INFO(l.line << " -> " << l.error);
                CHECK(l.ok);
            }
        return calculateMainSkillDps(b);
    };
    auto swampDot = [](const SkillDpsResult& r) {
        for (const AilmentDps& a : r.ailments)
            if (a.name == "Shadow Swamp") return a.dps;
        return 0.0;
    };
    const char* splatter = "Shadow Swamp: Splatter (Magnificent)";
    const char* gushing = "Shadow Swamp: Gushing Spring (Magnificent)";
    const char* waves = "Shadow Swamp: Overlapping Waves (Noble)";
    const char* still = "Shadow Swamp: Still Water (Noble)";
    const nlohmann::json none = nlohmann::json::array();
    const SkillDpsResult plain = run(nullptr, nullptr, none, false, {});
    const double casts = plain.castsPerSecond;
    REQUIRE(swampDot(plain) > 0.0);
    // Weakened under the Swamp.
    CHECK(run(nullptr, nullptr, none, false, {"+10% additional damage against Weakened enemies"}).hitDps / plain.hitDps == Approx(1.1));
    // A slotted Shadow Shot moves it twice a second: two more explosions a second, the move bonus on.
    const SkillDpsResult shot = run(nullptr, nullptr, none, true, {});
    CHECK(shot.hitDps / plain.hitDps == Approx((casts + 2.0) / casts));
    CHECK(swampDot(shot) / swampDot(plain) == Approx(1.26));
    CHECK(run(nullptr, nullptr, none, true, {}, {{"shadow swamp moves per second", 1}}).hitDps / plain.hitDps ==
          Approx((casts + 1.0) / casts));
    // Splatter: its 5 Shadow Shots a second (564-846 at -90%, against the 401 explosion) also move it.
    const SkillDpsResult splat = run(splatter, nullptr, none, false, {});
    CHECK(splat.hitDps / plain.hitDps == Approx((casts + 2.0 + 5.0 * 70.5 / 401.0) / casts));
    CHECK(swampDot(splat) / swampDot(plain) == Approx(1.26));
    // Overlapping Waves: 20 Shadow Shot hits in 4 s from Splatter, 28 with a slotted Shadow Shot too.
    const char* wave = "For every time the enemy has been hit by Shadow Shot recently, the supported skill deals +2.2% additional "
                       "damage to it. Stacks up to 66 times";
    CHECK(run(splatter, waves, {wave}, false, {}).hitDps / splat.hitDps == Approx(1.44));
    CHECK(run(splatter, waves, {wave}, true, {}).hitDps / splat.hitDps == Approx(1.616));
    CHECK(run(nullptr, waves, {wave}, false, {}).hitDps == Approx(plain.hitDps));
    // Gushing Spring: +17% added to the move bonus while it moves.
    const char* gush = "Whenever the Swamp Terra generated by the supported skill moves, +17% additional Damage Over Time (does not "
                       "apply to Ailment Damage). This effect stacks with the Base Movement Bonus";
    CHECK(swampDot(run(gushing, nullptr, none, true, {})) / swampDot(plain) == Approx(1.26));   // no tier line
    CHECK(swampDot(run(nullptr, still, none, false, {})) / swampDot(plain) == Approx(1.26));   // Still Water alone
    // Still Water: no moves even with Shadow Shot slotted, the bonus at its max (Gushing Spring's too once it has its line).
    const SkillDpsResult held = run(gushing, still, none, true, {});
    CHECK(held.hitDps / plain.hitDps == Approx(1.0));
    CHECK(swampDot(held) / swampDot(plain) == Approx(1.26));
    nlohmann::json gushLines = {gush};
    CHECK(swampDot(run(nullptr, gushing, gushLines, true, {})) / swampDot(plain) == Approx(1.43));
    CHECK(swampDot(run(still, gushing, gushLines, true, {})) / swampDot(plain) == Approx(1.43));
    CHECK(run(still, gushing, gushLines, true, {}).hitDps == Approx(plain.hitDps));
}

namespace {
// `main` (on the attack fixture's axe) with one canvas support in `slot`, extra ring lines, Config vars and other skills.
SkillDpsResult quickSupport(const char* main, const char* support, int slot, std::initializer_list<const char*> held,
                            std::initializer_list<const char*> ring = {}, const nlohmann::json& config = nlohmann::json::object(),
                            const nlohmann::json& others = nlohmann::json::array()) {
    nlohmann::json build = attackBuild(false, false);
    nlohmann::json supports = {nullptr, nullptr, nullptr, nullptr, nullptr};
    if (support) {
        nlohmann::json lines = nlohmann::json::array();
        for (const char* l : held) lines.push_back(l);
        supports[slot] = {{"name", support}, {"stars", 1}, {"lines", lines}};
    }
    build["skills"]["main"] = main;
    build["skills"]["active"] = {{{"name", main}, {"supports", supports}}};
    // A Focus skill worked out for its strike, as loadBuild does it (focusStrikeSkills); as the main skill it deals nothing itself.
    if (const nlohmann::json tags = gameData().skill(main)->value("tags", nlohmann::json::array()); std::ranges::find(tags, nlohmann::json("Focus")) != tags.end())
        build["skills"]["active"][0]["passive"] = true;
    for (const auto& o : others) build["skills"]["active"].push_back(o);
    nlohmann::json lines = nlohmann::json::array();
    for (const char* l : ring) lines.push_back(l);
    build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
    if (!config.empty()) build["config"] = config;
    const BuildState b = loadBuild(gameData(), build);
    for (const LineReport& l : b.lines)
        if (support && l.source.find(support) != std::string::npos) {
            INFO(l.line << " -> " << l.error);
            CHECK(l.ok);
        }
    return calculateMainSkillDps(b);
}

double componentDps(const SkillDpsResult& r, const std::string& name) {
    for (const ComponentDps& c : r.components)
        if (c.name == name) return c.dps;
    return -1.0;
}

bool breakdownHas(const SkillDpsResult& r, const std::string& section, const std::string& text) {
    const auto it = r.breakdown.sections.find(section);
    if (it == r.breakdown.sections.end()) return false;
    return std::ranges::any_of(it->second, [&](const std::string& l) { return l.find(text) != std::string::npos; });
}
}   // namespace

TEST_CASE("Ice Shot: only the lance hits its target; Batter lets the explosion hit it too (owner, 2026-12-08)") {
    const SkillDpsResult plain = quickSupport("Ice Shot", nullptr, 0, {});
    CHECK(componentDps(plain, "explosion") == 0.0);
    CHECK(componentDps(plain, "icy lances") > 0.0);
    const SkillDpsResult batter = quickSupport("Ice Shot", "Ice Shot: Batter (Noble)", 4, {"-2% additional damage for the supported skill"});
    CHECK(componentDps(batter, "explosion") == Approx(componentDps(batter, "icy lances") * 204.0 / 407.0));
}

TEST_CASE("Rain of Arrows: Payback hits again on the way up; Config sets the arrows landing (owner, 2026-12-08)") {
    const SkillDpsResult plain = quickSupport("Rain of Arrows", nullptr, 0, {});
    CHECK(plain.projectiles == Approx(15.0));
    const SkillDpsResult payback = quickSupport("Rain of Arrows", "Rain of Arrows: Payback (Noble)", 4, {"-33% additional damage for the supported skill"});
    CHECK(payback.projectiles == Approx(30.0));
    CHECK(payback.hitsPerCast == Approx(1.0 + 29.0 * 0.3));
    // The arrows spread too wide for all of them to land: Config "rain of arrows projectiles hitting the dummy".
    const nlohmann::json five = {{"vars", {{"rain of arrows projectiles hitting the dummy", 5}}}};
    CHECK(quickSupport("Rain of Arrows", nullptr, 0, {}, {}, five).projectiles == Approx(5.0));
    CHECK(quickSupport("Rain of Arrows", "Rain of Arrows: Payback (Noble)", 4, {"-33% additional damage for the supported skill"}, {}, five)
              .projectiles == Approx(10.0));
}

TEST_CASE("Icy Blade: Quick Freeze, explosions against a Frozen dummy (owner, 2026-12-08)") {
    const char* line = "When the supported skill's Steep Strike hits a Frozen enemy, explosions generated deal +50% additional Hit Damage";
    const nlohmann::json frozen = {{"flags", nlohmann::json::array({"frozen"})}};
    const SkillDpsResult with = quickSupport("Icy Blade", "Icy Blade: Quick Freeze (Magnificent)", 2, {line}, {}, frozen);
    const SkillDpsResult without = quickSupport("Icy Blade", "Icy Blade: Quick Freeze (Magnificent)", 2, {}, {}, frozen);
    CHECK(componentDps(with, "explosion") == Approx(componentDps(without, "explosion") * 1.5));
    CHECK(componentDps(with, "steep strike") == Approx(componentDps(without, "steep strike")));
    // Not Frozen: nothing.
    const nlohmann::json thawed = {{"flags", nlohmann::json::array()}};
    CHECK(componentDps(quickSupport("Icy Blade", "Icy Blade: Quick Freeze (Magnificent)", 2, {line}, {}, thawed), "explosion") ==
          Approx(componentDps(quickSupport("Icy Blade", "Icy Blade: Quick Freeze (Magnificent)", 2, {}, {}, thawed), "explosion")));
}

TEST_CASE("Thunder Focus: Overflow, each Thunderstrike hits twice (owner, 2026-12-08)") {
    const nlohmann::json triggered = {{"vars", {{"triggered casts per second", 1}}}};
    const SkillDpsResult r = quickSupport("Thunder Focus", "Thunder Focus: Overflow (Noble)", 4, {"+2% additional damage for the supported skill"}, {}, triggered);
    CHECK(breakdownHas(r, "DPS", "thunderstrike: 1109% weapon damage x2"));
}

TEST_CASE("Ghost Blade Einherjar: Eruption, a chance of a max-count cast (owner, 2026-12-08)") {
    const SkillDpsResult r = quickSupport("Ghost Blade Einherjar", "Ghost Blade Einherjar: Eruption (Noble)", 4,
                                          {"When a Sentry deployed by the supported skill casts a skill, +22.0% chance for that cast's Multistrike Count to reach the max"},
                                          {"+150% Multistrike Chance"});
    CHECK(breakdownHas(r, "Multistrike", "22% chance of a max-count attack"));
}

TEST_CASE("Nether Grasp: Extermination, +20% damage taken in the central area (owner, 2026-12-08)") {
    const ParseResult p = parseModLine("The supported skill creates a fan-shaped Nether Grasp. + 20% additional damage taken by enemies "
                                       "inside the Nether Terra's central area");
    REQUIRE(p.ok);
    CHECK(p.mods.at(0).stat == "DamageTaken");
    CHECK(p.mods.at(0).value == Approx(20.0));
    CHECK(p.mods.at(0).conditions.at(0).flag == "enemy not at the center");
    CHECK(p.mods.at(0).conditions.at(0).negate);
}

TEST_CASE("Shadow Shot: Eradicate, its debuff makes the dummy take more Erosion Hit Damage (owner, 2026-12-08)") {
    // Shadow Shot beside Corrosive Throw (all Erosion): its +2 s cooldown and 4 s debuff keep it up the whole time.
    const nlohmann::json shadow = nlohmann::json::array({{{"name", "Shadow Shot"},
        {"supports", {nullptr, nullptr, {{"name", "Shadow Shot: Eradicate (Magnificent)"}, {"stars", 1},
                                         {"lines", {"+130% additional Empower Effect for the supported skill"}}}}}}});
    const SkillDpsResult plain = quickSupport("Corrosive Throw", nullptr, 0, {});
    const SkillDpsResult debuffed = quickSupport("Corrosive Throw", nullptr, 0, {}, {}, nlohmann::json::object(), shadow);
    CHECK(debuffed.hitDps == Approx(plain.hitDps * 1.23));   // 10%, scaled by its +130% Empower Effect (a player's report, 2027-01-02)
    // Well-Fought Battle on it: +10% Effect a cast, 3 stacks.
    nlohmann::json fought = shadow;
    fought[0]["supports"][0] = {{"name", "Well-Fought Battle"}, {"level", 20}};
    CHECK(quickSupport("Corrosive Throw", nullptr, 0, {}, {}, nlohmann::json::object(), fought).hitDps == Approx(plain.hitDps * 1.299));

    // The cooldown it gives Shadow Shot keeps Spell Burst from casting it (owner, tested in game 2026-12-30): one cast every 2 s.
    auto cast = [](bool eradicate) {
        return quickSupport("Shadow Shot", eradicate ? "Shadow Shot: Eradicate (Magnificent)" : nullptr, 2,
                            {"+130% additional Empower Effect for the supported skill"}, {"+3 Max Spell Burst"});
    };
    CHECK(cast(false).spellBurstCasts > 1.0);
    CHECK(cast(true).spellBurstCasts <= 1.0);
    CHECK(cast(true).castsPerSecond == Approx(0.5));
}

TEST_CASE("Damage penalties past -100% leave no damage, never negative damage (2026-12-30)") {
    const auto dps = [](const char* skill, const char* line) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"] = {{{"name", skill}, {"level", 20}}};
        if (line) build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {line}}});
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    for (const auto& [skill, line] : {std::pair{"Berserking Blade", "-400% Melee Damage"}, std::pair{"Chain Lightning", "-400% Spell Damage"},
                                      std::pair{"Path of Flames", "-400% Spell Damage"},
                                      std::pair{"Summon Thunder Magus", "+8% Spirit Magus Skill Area and -8% Spirit Magus Damage for every 5 levels"}}) {
        INFO(skill);
        const double plain = dps(skill, nullptr), less = dps(skill, line);
        CHECK(plain > 1.0);
        CHECK(less >= 0.0);
        CHECK(less < plain * 1e-6);
    }
}

TEST_CASE("Precise: Selfless, you take the aura at 10% (owner, 2026-12-08)") {
    // Lv. 20: "-90% additional Aura Effect received from the supported skill" and "+26% Aura effect".
    auto run = [](int auraOn, bool selfless) {
        nlohmann::json build = attackBuild(false, false);
        if (auraOn) {
            nlohmann::json supports = nlohmann::json::array();
            if (selfless) supports.push_back({{"name", "Precise: Selfless"}, {"level", 20}});
            build["skills"]["passive"] = {{{"name", "Weapon Amplification"}, {"level", 20}, {"supports", supports}}};
        }
        GameData data = attackData();
        for (const char* n : {"Weapon Amplification", "Precise: Selfless"}) data.skills[n] = *gameData().skill(n);
        return calculateMainSkillDps(loadBuild(data, build)).hitDps;
    };
    const double plain = run(false, false);
    // Weapon Amplification Lv. 20: +35% additional Physical Damage.
    CHECK(run(true, false) == Approx(plain * 1.35));
    CHECK(run(true, true) == Approx(plain * (1.0 + 0.35 * 1.26 * 0.1)));
}

TEST_CASE("Focused Shot: Snipe, Critical Strike Rating by distance as Fervor's (owner, 2026-12-08)") {
    const char* snipe = "While an Aiming Skill is active, increases the Critical Strike Rating of the supported skill based on "
                        "the distance between the character and the enemy, up to +390% Critical Strike Rating against distant enemies";
    auto at = [&](double metres, bool support) {
        const nlohmann::json config = {{"vars", {{"metres from the dummy", metres}}}};
        return quickSupport("Focused Shot", support ? "Focused Shot: Snipe (Noble)" : nullptr, 4, {snipe}, {}, config)
            .critChanceUncapped;
    };
    // Full at 4 m or more, none at 0 m, evenly between.
    CHECK(at(0.0, true) == Approx(at(0.0, false)));
    CHECK(at(4.0, true) > at(4.0, false));
    CHECK(at(8.0, true) == Approx(at(4.0, true)));
    CHECK(at(2.0, true) - at(0.0, true) == Approx((at(4.0, true) - at(0.0, true)) / 2.0));
}

TEST_CASE("Wilting Beam: Rapid Completion, faster max-stack Reaping per extra Beam (owner, 2026-12-08)") {
    const char* rapid = "For every +1 Beam the supported skill has, +26.0% additional Reaping Recovery Speed for Reaping that "
                        "is triggered when this skill reaches max channeled stacks";
    auto reaps = [&](const char* beams) {
        return quickSupport("Wilting Beam", "Wilting Beam: Rapid Completion (Noble)", 4, {rapid}, {"+200% Cast Speed", beams})
            .reapsPerSecond;
    };
    // Channelled this fast its Reaping waits on its 1.25 s cooldown; the base Beam is not counted.
    CHECK(reaps("+0% Cast Speed") == Approx(0.8));
    CHECK(reaps("+2 Beams") == Approx(0.8 * 1.52));
}

TEST_CASE("Acuteness Focus: Dull Pain, Acute Strike's damage at +44% Hit Damage (owner, 2026-12-08)") {
    auto girth = [](const char* smash) {
        std::ifstream in(std::string(TOB_DATA_DIR) + "/builds/Girth_Rosa.json");
        nlohmann::json build = nlohmann::json::parse(in);
        build["skills"]["main"] = "Berserking Blade";
        nlohmann::json supports = {nullptr, nullptr, nullptr, nullptr,
                                   {{"name", "Acuteness Focus: Dull Pain (Noble)"}, {"stars", 1},
                                    {"lines", {std::string("The supported skill no longer casts Acute Strike. Instead it casts "
                                                           "Acute Smash on up to 1 enemy. ") + smash}}}};
        build["skills"]["passive"][3] = {{"name", "Acuteness Focus"}, {"supports", supports}};
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    // In game Acute Smash is Acute Strike's damage with the line's multiplier, in a bigger area.
    const SkillDpsResult none = girth("+0% additional Hit Damage dealt by Smash.");
    const SkillDpsResult dull = girth("+44% additional Hit Damage dealt by Smash.");
    REQUIRE(none.focusDps > 0.0);
    // (Its strikes' small share of non-Hit damage keeps it a hair under x1.44.)
    CHECK(dull.focusDps == Approx(none.focusDps * 1.44).epsilon(1e-3));
    CHECK(dull.hitDps == Approx(none.hitDps));
}

TEST_CASE("Savage Charge: Infuriate, 200% of the Attack Speed bonus restores Demolisher Charge (owner, 2026-12-08)") {
    // The owner's sheet: +52% Attack Speed read +104% Demolisher Charge Restoration Speed; the skill's own +100% additional
    // Attack Speed is left out.
    const SkillDpsResult plain = quickSupport("Savage Charge", nullptr, 0, {}, {"+52% Attack Speed"});
    CHECK(plain.demolisherEvery == Approx(3.0));
    const SkillDpsResult infuriate = quickSupport("Savage Charge", "Savage Charge: Infuriate (Magnificent)", 2,
                                                  {"+28% additional damage for the supported skill"}, {"+52% Attack Speed"});
    CHECK(infuriate.demolisherEvery == Approx(3.0 / 2.04));
}

TEST_CASE("Fallen Star: Starfall, a giant Comet hitting twice every 50 Comet hits (owner, 2026-12-08)") {
    const SkillDpsResult plain = quickSupport("Fallen Star", nullptr, 0, {});
    CHECK(plain.hitsPerCast == Approx(1.0 + 2.0 * 0.3));
    // Every Comet that hits gives a Charge (owner), the giant Comet's 2 hits too: 3 a wave bring 3/48 giant Comets, each
    // 2 hits at +124% additional Hit Damage.
    const SkillDpsResult starfall = quickSupport(
        "Fallen Star", "Fallen Star: Starfall (Noble)", 4,
        {"Gains 1 stack of Charge when the supported skill hits. At 50 Charge stack(s), the supported skill casts an additional wave of Starfall",
         "+124% additional Hit Damage for this skill when casting Starfall"});
    CHECK(starfall.hitsPerCast == Approx(1.6 + 3.0 / 48.0 * 2.0 * 2.24));
}

TEST_CASE("Voltaic Ripple: Turmoil, its damage over time rolls 30%-300% (owner, 2026-12-08)") {
    const char* turmoil = "Damage Over Time dealt by the supported skill changes randomly between 30% and 300% instead";
    const char* tier = "-20% additional damage for the supported skill";
    const SkillDpsResult none = quickSupport("Voltaic Ripple", "Voltaic Ripple: Turmoil (Noble)", 4, {tier});
    const SkillDpsResult rolled = quickSupport("Voltaic Ripple", "Voltaic Ripple: Turmoil (Noble)", 4, {tier, turmoil});
    REQUIRE(ailmentDps(none, "Voltaic Ripple") > 0.0);
    // The card's line is in both (a fixed line); written twice it changes nothing. Against the 50%-150% roll: x1.65.
    CHECK(ailmentDps(rolled, "Voltaic Ripple") == Approx(ailmentDps(none, "Voltaic Ripple")));
    const SkillDpsResult plain = quickSupport("Voltaic Ripple", nullptr, 0, {});
    CHECK(ailmentDps(none, "Voltaic Ripple") == Approx(ailmentDps(plain, "Voltaic Ripple") * 0.8 * 1.65));
    // Lucky Damage: the better of two rolls, 30% + 270% x 2/3 = 210% (116.7% without Turmoil).
    const SkillDpsResult lucky = quickSupport("Voltaic Ripple", "Voltaic Ripple: Turmoil (Noble)", 4, {tier}, {"Lucky Damage"});
    const SkillDpsResult plainLucky = quickSupport("Voltaic Ripple", nullptr, 0, {}, {"Lucky Damage"});
    CHECK(ailmentDps(lucky, "Voltaic Ripple") == Approx(ailmentDps(plainLucky, "Voltaic Ripple") * 0.8 * 2.1 / (0.5 + 2.0 / 3.0)));
}

TEST_CASE("Storm Field: Conduction, +6.2% a Currents target, up to 12 (owner, 2026-12-08)") {
    const char* targets = "+4 to the max targets hit by the supported skill's electric current";
    const char* boost = "Changes the supported skill's Currents to +6.2% additional Hit Damage for each enemy hit";
    auto run = [&](bool conduction, double count) {
        const nlohmann::json config = {{"vars", {{"currents targets", count}}}};
        return quickSupport("Storm Field", conduction ? "Storm Field: Conduction (Noble)" : nullptr, 4, {targets, boost}, {}, config)
            .hitDps;
    };
    // The dummy and you: 1.124 against 1.06. At 12 targets 1.744; 8 targets cap the plain skill at 1.24.
    CHECK(run(true, 2) == Approx(run(false, 2) / 1.06 * 1.124));
    CHECK(run(true, 12) == Approx(run(false, 12) / 1.24 * 1.744));
    CHECK(run(true, 20) == Approx(run(true, 12)));
}

TEST_CASE("Frost Terra: Winter's Bite, +13% Cold Damage taken, +85% a Terra Charge (owner, 2026-12-08)") {
    const char* bite = "The Terra spawned by the supported skill inflicts a debuff on enemies on it, making them take +13% "
                       "additional Cold Damage. When casting this skill, each stack of Terra Charge makes the debuff effect "
                       "additionally +85% , stacking up to 4 stacks, but no longer additionally increases this skill's damage";
    const SkillDpsResult plain = quickSupport("Frost Terra", nullptr, 0, {});
    const SkillDpsResult bitten = quickSupport("Frost Terra", "Frost Terra: Winter's Bite (Noble)", 4, {bite});
    REQUIRE(ailmentDps(plain, "Frost Terra") > 0.0);
    // 1 Charge a cast: its own +26% goes, the debuff gives 13 x 1.85 = 24.05%.
    CHECK(ailmentDps(bitten, "Frost Terra") == Approx(ailmentDps(plain, "Frost Terra") / 1.26 * 1.2405));
    CHECK(breakdownHas(bitten, "Enemy debuffs", "+24.05% additional Cold Damage taken"));
}

TEST_CASE("Inexhaustible Barrage: 5 stacks at most add waves; Landslide and Bombard (owner, 2026-12-08)") {
    auto run = [](std::initializer_list<const char*> lines, const char* weapon = nullptr) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Inexhaustible Barrage";
        build["skills"]["active"][0]["name"] = "Inexhaustible Barrage";
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        if (weapon) build["config"]["flags"] = nlohmann::json::array({weapon});
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const double plain = run({}).hitDps;   // 1 + 5 waves of 6 projectiles every 6 attacks
    // Stacks past 5 add no waves: 7 stacks, 8 attacks a cycle, still 6 waves.
    CHECK(run({"+2 Max Channeled Stacks"}).hitDps == Approx(plain * 6.0 / 8.0));
    // Landslide: each wave a 25% chance of one more after it, with a cannon only: 6 + 1.5 waves on average.
    const char* landslide = "There is a 25% chance to replenish 1 barrage wave after each barrage wave of the supported skill while using a cannon";
    CHECK(run({landslide}).hitDps == Approx(plain));
    CHECK(run({landslide}, "wielding a cannon").hitDps == Approx(plain * 7.5 / 6.0));
    // The extra waves come after the others and take the per-wave bonus of later waves: x(1 + 0.6 (N - 1)) for the Nth.
    double total = 0.0;
    for (int j = 0; j <= 6; ++j) {
        double choose = 1.0;
        for (int i = 0; i < j; ++i) choose = choose * (6 - i) / (i + 1);
        const double k = 6.0 + j;
        total += choose * std::pow(0.25, j) * std::pow(0.75, 6 - j) * (k + 0.6 * k * (k - 1.0) / 2.0);
    }
    CHECK(run({landslide, "Barrage Skills +60% damage increase per wave"}, "wielding a cannon").hitDps == Approx(plain * total / 6.0));
    // Bombard: with a cannon +10% damage increase per wave (x1.25 over 6 waves); with a gun each later wave fires 1 more
    // (owner: like the damage increase): 6, 7, ... 11, 51 projectiles.
    const char* cannon = "+10% damage increase per wave for the supported skill when using a cannon";
    CHECK(run({cannon}, "wielding a cannon").hitDps == Approx(plain * 1.25));
    CHECK(run({cannon}).hitDps == Approx(plain));
    const char* gun = "For every Barrage wave, +1 Projectile Quantity for the supported skill when using a gun";
    CHECK(run({gun}, "wielding a gun").hitDps == Approx(plain * 51.0 / 36.0));
    // With "+60% damage increase per wave" each wave's projectiles take its own: sum of (6 + m)(1 + 0.6 m), m = 0..5.
    double grown = 0.0;
    for (int m = 0; m < 6; ++m) grown += (6.0 + m) * (1.0 + 0.6 * m);
    CHECK(run({gun, "Barrage Skills +60% damage increase per wave"}, "wielding a gun").hitDps == Approx(plain * grown / 36.0));
    CHECK(run({gun}).hitDps == Approx(plain));
}

TEST_CASE("Chain Lightning: Web of Lightning and Merge together hit the dummy again (owner, 2026-12-08)") {
    auto run = [](bool web, bool merge) {
        nlohmann::json build = attackBuild(false, false);
        nlohmann::json supports = {nullptr, nullptr, nullptr, nullptr, nullptr};
        if (web) supports[2] = {{"name", "Chain Lightning: Web of Lightning (Magnificent)"}, {"stars", 1}, {"lines", nlohmann::json::array()}};
        if (merge) supports[4] = {{"name", "Chain Lightning: Merge (Noble)"}, {"stars", 1}, {"lines", nlohmann::json::array()}};
        build["skills"]["main"] = "Chain Lightning";
        build["skills"]["active"] = {{{"name", "Chain Lightning"}, {"supports", supports}}};
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    CHECK(run(false, false).hitsPerCast == Approx(1.0));
    CHECK(run(true, false).hitsPerCast == Approx(1.0));
    CHECK(run(false, true).hitsPerCast == Approx(1.0));
    // 2 Jumps: 2 more chains, each at Merge's 80% falloff.
    CHECK(run(true, true).hitsPerCast == Approx(1.4));
}

TEST_CASE("Serpent Beam: a spell Combo, as the attack Combos; Twin Blaze and Barrage (owner, 2026-12-08)") {
    auto run = [](nlohmann::json supports, std::initializer_list<const char*> ring = {}) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Serpent Beam";
        build["skills"]["active"] = {{{"name", "Serpent Beam"}, {"supports", supports}}};
        nlohmann::json lines = nlohmann::json::array();
        for (const char* l : ring) lines.push_back(l);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    // Serpent Bind (+30% damage taken for 2 s, from Starter 1): on Starter 2 and the Finisher; the 2.27 s combo is too long for
    // the next Starter 1.
    constexpr double kBind = 1.3;
    const nlohmann::json none = nlohmann::json::array();
    const SkillDpsResult plain = run(none);
    const double s1 = componentDps(plain, "combo starter 1"), s2 = componentDps(plain, "combo starter 2"),
                 fin = componentDps(plain, "combo finisher");
    REQUIRE(s1 > 0.0);
    CHECK(s2 == Approx(s1 * kBind));
    // 2 Starters, 2 Combo Points: the Finisher x(1 + 30% x 2); each stage's DPS share is its damage over the combo's time.
    CHECK(fin == Approx(s1 * 1.6 * kBind));
    CHECK(plain.dps == Approx(s1 + s2 + fin));
    // Its -33% additional Cast Speed: the combo takes 2 + 1/0.67 casts' time.
    CHECK(plain.castsPerSecond == Approx(3.0 / (2.0 + 1.0 / 0.67) * 1.54));
    // Twin Blaze: the Fire Snake recasts the Finisher.
    const nlohmann::json twin = {{"name", "Serpent Beam: Twin Blaze (Noble)"}, {"stars", 1}, {"lines", none}};
    const SkillDpsResult blaze = run({nullptr, nullptr, nullptr, nullptr, twin});
    CHECK(componentDps(blaze, "combo finisher") == Approx(componentDps(blaze, "combo starter 1") * 3.2 * kBind));
    // Barrage: +100% chance per +1 Beam with one extra Beam: one more Finisher beam, in full; the Snake fires it too.
    const nlohmann::json barrage = {{"name", "Serpent Beam: Barrage (Magnificent)"}, {"stars", 1},
                                    {"lines", {"+100.0% chance for the Combo Finisher of the supported skill to fire an additional "
                                               "beam per +1 Beam(s) (guaranteed to fire multiple beams when above 100%)"}}};
    const SkillDpsResult beams = run({nullptr, nullptr, barrage, nullptr, nullptr}, {"+1 Beams"});
    CHECK(componentDps(beams, "combo finisher") == Approx(componentDps(beams, "combo starter 1") * 3.2 * kBind));
    const SkillDpsResult both = run({nullptr, nullptr, barrage, nullptr, twin}, {"+1 Beams"});
    CHECK(componentDps(both, "combo finisher") == Approx(componentDps(both, "combo starter 1") * 6.4 * kBind));
    CHECK(componentDps(run({nullptr, nullptr, barrage, nullptr, nullptr}), "combo finisher") ==
          Approx(componentDps(run({nullptr, nullptr, barrage, nullptr, nullptr}), "combo starter 1") * 1.6 * kBind));
}

// Owner's four clips, 2026-12-29.
TEST_CASE("Serpent Beam cast by Tangles: one combo for all; Dual Kismet: Peerless's Finisher charge and 0.3 s reset") {
    auto run = [](bool tangle, std::initializer_list<const char*> ring) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Serpent Beam";
        nlohmann::json supports = nlohmann::json::array();
        if (tangle) supports.push_back({{"name", "Spell Tangle"}, {"level", 20}});
        build["skills"]["active"] = {{{"name", "Serpent Beam"}, {"supports", supports}}};
        nlohmann::json lines = nlohmann::json::array();
        for (const char* l : ring) lines.push_back(l);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    const char *charge = "+1 Combo Finisher charge", *reset = "The time before Combo Sequence resets is fixed at 0.3s";
    constexpr double kBind = 1.3;
    auto ratio = [](const SkillDpsResult& r, const char* stage) { return componentDps(r, stage) / componentDps(r, "combo starter 1"); };
    // By hand: the Finisher twice, each with both points; the combo takes 2 + 2/0.67 casts' time. The reset does nothing.
    const SkillDpsResult hand = run(false, {charge});
    CHECK(ratio(hand, "combo finisher") == Approx(2.0 * 1.6 * kBind));
    CHECK(hand.castsPerSecond == Approx(4.0 / (2.0 + 2.0 / 0.67) * 1.54));
    CHECK(run(false, {charge, reset}).dps == Approx(hand.dps));
    // One Tangle at 1.69 casts/s, 18 whole frames: no slower Finisher, and the 1.8 s combo keeps Serpent Bind on Starter 1.
    const SkillDpsResult one = run(true, {"+10% Cast Speed"});
    REQUIRE(one.tangles == Approx(1.0));
    CHECK(one.castsPerSecond == Approx(30.0 / 18.0));
    CHECK(ratio(one, "combo finisher") == Approx(1.6));
    // With the 0.3 s reset only Starter 1 is left; from about 2.6 casts/s the combo holds again, its Finisher twice.
    const SkillDpsResult lost = run(true, {charge, reset});
    CHECK(componentDps(lost, "combo finisher") <= 0.0);
    CHECK(lost.dps == Approx(componentDps(lost, "combo starter 1")));
    CHECK(componentDps(run(true, {charge, reset, "+60% Cast Speed"}), "combo finisher") <= 0.0);   // 2.31/s
    const SkillDpsResult fast = run(true, {charge, reset, "+80% Cast Speed"});                     // 2.73/s
    CHECK(ratio(fast, "combo finisher") == Approx(3.2));
    CHECK(fast.castsPerSecond == Approx(30.0 / 11.0));
    // Two Tangles: a cast every 0.22 s at 2.31 casts/s, so the combo holds.
    const SkillDpsResult two = run(true, {charge, reset, "+60% Cast Speed", "You can apply 1 additional Tangle(s) to enemies"});
    REQUIRE(two.tangles == Approx(2.0));
    CHECK(ratio(two, "combo finisher") == Approx(3.2));
}

TEST_CASE("Serpent Beam: Inferno: the Finisher grows with the Finishers of the last 4 s (2026-12-29)") {
    auto run = [](const char* line, std::initializer_list<const char*> ring, std::optional<double> count = {}) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Serpent Beam";
        const nlohmann::json inferno = {{"name", "Serpent Beam: Inferno (Magnificent)"}, {"stars", 1}, {"lines", {line}}};
        build["skills"]["active"] = {{{"name", "Serpent Beam"}, {"supports", {nullptr, nullptr, inferno, nullptr, nullptr}}}};
        nlohmann::json lines = nlohmann::json::array();
        for (const char* l : ring) lines.push_back(l);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        if (count) build["config"]["vars"]["time the supported skill casts a combo finisher recently"] = *count;
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    const char *none = "+0% additional damage for the supported skill",
               *line = "+5% additional Hit Damage for Combo Finishers for each time the supported skill casts a Combo Finisher recently. Stacks up to 5 time(s) (multiplies)";
    auto finisher = [&](std::initializer_list<const char*> ring, std::optional<double> count = {}) {
        return componentDps(run(line, ring, count), "combo finisher") / componentDps(run(none, ring), "combo finisher");
    };
    // A 2.27 s combo: 1.76 Finishers in 4 s, so 2 of them 76% of the time and 1 the rest.
    const double recent = 4.0 * 1.54 / (2.0 + 1.0 / 0.67), part = recent - 1.0;
    CHECK(finisher({}) == Approx((1.0 - part) * 1.05 + part * 1.05 * 1.05));
    CHECK(componentDps(run(line, {}), "combo starter 1") == Approx(componentDps(run(none, {}), "combo starter 1")));
    CHECK(finisher({"+900% Cast Speed"}) == Approx(std::pow(1.05, 5)));   // at most 5
    CHECK(finisher({}, 3.0) == Approx(std::pow(1.05, 3)));                // Config
}

TEST_CASE("Serpent Beam: Torrent: only the Finisher bursts, by hand and by Burst Activation (owner, 2026-12-08)") {
    auto run = [](std::initializer_list<const char*> ring, bool medium = false) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Serpent Beam";
        const nlohmann::json torrent = {{"name", "Serpent Beam: Torrent (Noble)"}, {"stars", 1},
                                        {"lines", {"-25.0% additional Hit Damage for the Combo Finisher of the supported skill"}}};
        build["skills"]["active"] = {{{"name", "Serpent Beam"}, {"supports", {nullptr, nullptr, nullptr, nullptr, torrent}}}};
        nlohmann::json lines = nlohmann::json::array();
        for (const char* l : ring) lines.push_back(l);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        BuildState st = loadBuild(gameData(), build);
        if (medium) st.main.autoCast = st.main.triggerCanBurst = true;
        return calculateMainSkillDps(st);
    };
    constexpr double kBind = 1.3;   // Serpent Bind on the Finisher, not on Starter 1 (combos over 2 s)
    auto ratio = [](const SkillDpsResult& r) { return componentDps(r, "combo finisher") / componentDps(r, "combo starter 1"); };
    // No Spell Burst: the Finisher x1.6 (2 Combo Points) x0.75.
    CHECK(ratio(run({})) == Approx(kBind * 1.2));
    // By hand, +2 Max Spell Burst: a combo takes (2 + 1/0.67) / 1.54 = 2.27 s, longer than the 2 s charge, so every
    // Finisher bursts, 3 casts, and the burst holds the next Starter back by one Finisher cast time (1/0.67 / 1.54 s).
    const SkillDpsResult hand = run({"+2 Max Spell Burst"});
    const double finisher = 1.0 / 0.67 / 1.54, combo = 2.0 / 1.54 + finisher + finisher;
    CHECK(ratio(hand) == Approx(kBind * 1.2 * 3.0));
    CHECK(hand.spellBurstsPerSecond == Approx(1.0 / combo));
    CHECK(hand.castsPerSecond == Approx(3.0 / combo));
    // A 4 s charge: the next Finisher (2.27 + 0.97 s after) is short of it, the one after bursts: every second
    // Finisher, (1 + 3) / 2 on average.
    CHECK(ratio(run({"+2 Max Spell Burst", "-50% Spell Burst Charge Speed"})) == Approx(kBind * 1.2 * 2.0));
    // Lines for skills cast by Spell Burst reach the Finisher's burst casts only.
    const SkillDpsResult more = run({"+2 Max Spell Burst", "+50% additional Hit Damage for skills cast by Spell Burst"});
    CHECK(ratio(more) == Approx(kBind * 1.2 * 3.0 * 1.5));
    CHECK(componentDps(more, "combo starter 1") == Approx(componentDps(hand, "combo starter 1")));
    // Burst Activation: both Starters and the Finisher's burst every 60 + 2 frames.
    const SkillDpsResult triggered = run({"+2 Max Spell Burst"}, true);
    CHECK(ratio(triggered) == Approx(kBind * 1.2 * 3.0));
    CHECK(triggered.castsPerSecond == Approx(3.0 / (62.0 / 30.0)));
    CHECK(triggered.spellBurstsPerSecond == Approx(30.0 / 62.0));
    CHECK(triggered.dps == Approx(hand.dps * combo / (62.0 / 30.0)));
}

// Coverage pass, 2026-12-26.
TEST_CASE("Serpent Bind reaches the next Starter 1 when the combo takes under 2 s") {
    auto starters = [](const char* speed) {
        const SkillDpsResult r = quickSupport("Serpent Beam", nullptr, 0, {}, {speed});
        return componentDps(r, "combo starter 2") / componentDps(r, "combo starter 1");
    };
    CHECK(starters("+0% Cast Speed") == Approx(1.3));   // 2.27 s
    CHECK(starters("+100% Cast Speed") == Approx(1.0));
}

TEST_CASE("Ring of Ice: Cascade: a fifth of the rings make another") {
    const char* held = "-25% additional damage for the supported skill";
    const SkillDpsResult plain = quickSupport("Ring of Ice", nullptr, 0, {});
    const SkillDpsResult with = quickSupport("Ring of Ice", "Ring of Ice: Cascade (Noble)", 4, {held});
    CHECK(with.castsPerSecond == Approx(plain.castsPerSecond * 1.2));
    CHECK(with.dps == Approx(plain.dps * 1.2 * 0.75));
}

TEST_CASE("Charged Pummel: Charge Reduction charges every release; Connected starts at the Max bonus") {
    const char* none = "+0% additional damage for the supported skill";
    const std::initializer_list<const char*> fast = {"+200% Attack Speed"};
    CHECK(breakdownHas(quickSupport("Charged Pummel", "Charged Pummel: Charge Reduction (Noble)", 4, {none}, fast), "DPS", "consumed by 100% of releases"));
    CHECK_FALSE(breakdownHas(quickSupport("Charged Pummel", nullptr, 0, {}, fast), "DPS", "consumed by 100% of releases"));
    // +2 Max is +2 Min too; the ring's own +1 Min does not count with it.
    const std::initializer_list<const char*> stacks = {"+2 Max Channeled Stacks", "+1 Min Channeled Stacks"};
    CHECK(breakdownHas(quickSupport("Charged Pummel", "Charged Pummel: Connected (Magnificent)", 2, {none}, stacks), "Channelling", "Max 7, Min 2"));
    CHECK(breakdownHas(quickSupport("Charged Pummel", nullptr, 0, {}, stacks), "Channelling", "Max 7, Min 1"));
}

TEST_CASE("Vigilant Guard: +1.5% additional damage for every 10% Block Chance with a Shield, up to 15%") {
    auto run = [](bool support, const char* block, bool shield, bool hit = false) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Fire Burst";
        build["skills"]["active"] = {{{"name", "Fire Burst"}, {"supports", nlohmann::json::array()}}};
        if (support) build["skills"]["active"][0]["supports"].push_back({{"name", "Vigilant Guard"}, {"level", 20}});
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {block}}});
        if (shield) build["config"]["flags"].push_back("holding a shield");
        if (hit) build["config"]["flags"].push_back("taken damage recently");
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    const double none = run(false, "+30% Attack Block Chance", true);
    CHECK(run(true, "+30% Attack Block Chance", true) == Approx(none * 1.045));
    CHECK(run(true, "+200% Attack Block Chance", true) == Approx(none * 1.15));
    CHECK(run(true, "+30% Attack Block Chance", false) == Approx(none));
    // +100% Vigilance Effect once you have taken damage (Config), the cap doubled with it.
    CHECK(run(true, "+30% Attack Block Chance", true, true) == Approx(none * 1.09));
    CHECK(run(true, "+200% Attack Block Chance", true, true) == Approx(none * 1.30));
    CHECK(run(true, "+30% Attack Block Chance", false, true) == Approx(none));
}

TEST_CASE("Barbarian Intimidation needs a Steep Strike; Paralysis and Weaken in turn are up half the time each") {
    const char* king = "Inflicts Barbarian Intimidation on enemies when Steep Strike hits an enemy";
    const std::initializer_list<const char*> crits = {"+2000% Critical Strike Rating"};
    const SkillDpsResult plain = quickSupport("Icy Blade", nullptr, 0, {}, crits);
    REQUIRE(plain.critChance == Approx(1.0));
    CHECK(quickSupport("Icy Blade", nullptr, 0, {}, {"+2000% Critical Strike Rating", king}).dps == Approx(plain.dps * 1.15));
    const double strike = quickSupport("Ice Shot", nullptr, 0, {}, crits).dps;
    CHECK(quickSupport("Ice Shot", nullptr, 0, {}, {"+2000% Critical Strike Rating", king}).dps == Approx(strike));
    // Every 4 s one of the two, each for its 4 s; every 5 s, 4 of every 10 s.
    const double bolt = quickSupport("Fire Burst", nullptr, 0, {}).dps;
    CHECK(quickSupport("Fire Burst", nullptr, 0, {}, {"Inflicts Paralysis or Weaken on enemies within 10m in turn. Cooldown: 4 s"}).dps ==
          Approx(bolt * 1.075));
    CHECK(quickSupport("Fire Burst", nullptr, 0, {}, {"Inflicts Paralysis or Weaken on enemies within 10m in turn. Cooldown: 5 s"}).dps ==
          Approx(bolt * 1.06));
    // One type of Crowd Control at a time.
    CHECK(quickSupport("Fire Burst", nullptr, 0, {}, {"Inflicts Paralysis or Weaken on enemies within 10m in turn. Cooldown: 4 s",
                                                     "For every type of crowd control effect the enemy has, you and your Minions deal +3% additional damage to them"}).dps ==
          Approx(bolt * 1.075 * 1.03));
}

TEST_CASE("Summon Spider Tank: Steamroll: a Pulse of 250% on every 13th hit") {
    const char* none = "+0% additional damage for Minions summoned by the supported skill";
    const double plain = quickSupport("Summon Spider Tank", nullptr, 0, {}).dps;
    CHECK(quickSupport("Summon Spider Tank", "Summon Spider Tank: Steamroll (Magnificent)", 2, {none}).dps ==
          Approx(plain * (1.0 + 2.5 / 13.0)));
}

TEST_CASE("Corrosive Shot: Degeneration: a chance of one more Wilt for each of its Terras") {
    // The line is on the card, whatever was rolled (canvasFixedLines).
    const auto gain = [](const char* gear, bool atFull) {
        const nlohmann::json config = {{"flags", {"cast terra at full charges"}}};
        const auto wilt = [&](const char* support) {
            return ailmentDps(quickSupport("Corrosive Shot", support, 4, {"+0% additional damage for the supported skill"},
                                           {"Adds 10 - 30 Base Wilt Damage", "+20% Wilt chance", gear}, atFull ? config : nlohmann::json::object()), "wilt");
        };
        return wilt("Corrosive Shot: Degeneration (Noble)") / wilt(nullptr);
    };
    CHECK(gain("+0 Max Terra Quantity", true) == Approx(1.5));
    // A second one is up only when cast before the first ends.
    CHECK(gain("+1 Max Terra Quantity", false) == Approx(1.5));
    CHECK(gain("+1 Max Terra Quantity", true) == Approx(2.0));
}

TEST_CASE("A Vorax neck's Terra Charge on using a Terra Skill shortens the wait for full charges") {
    const char* neck = "80% chance to gain 1 charge stacks when using a Terra Skill";
    CHECK(parseModLine(neck, "test").ok);
    const nlohmann::json full = {{"flags", {"cast terra at full charges"}}, {"vars", {{"split projectiles hitting the dummy", 1}}}};
    // 4 Charges at 0.5 s each: 2 s, or 1.6 s with 0.8 of one given by the cast.
    CHECK(breakdownHas(quickSupport("Corrosive Shot", nullptr, 0, {}, {"Max Terra Charge Stacks +3"}, full), "Terra", "cast every 2 s"));
    CHECK(breakdownHas(quickSupport("Corrosive Shot", nullptr, 0, {}, {"Max Terra Charge Stacks +3", neck}, full), "Terra", "cast every 1.6 s"));
    CHECK(quickSupport("Fire Burst", nullptr, 0, {}, {neck}).dps == Approx(quickSupport("Fire Burst", nullptr, 0, {}).dps));
}

TEST_CASE("Fire Burst canvases: Heart of Flame per charge, Prairie Fire stacks along the burst (owner, 2026-12-08)") {
    auto burst = [](std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Bolt";
        build["skills"]["active"][0]["name"] = "Test Bolt";
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const double plain = burst({}).hitDps;
    // 2 casts a second, 2 s charge, a burst every 4 cast times: 1 plain cast a second, 0.5 bursts of N + 1 casts.
    const char* heart = "When the supported skill activates Spell Burst, skills cast by Spell Burst deal +16% additional Hit Damage to "
                        "enemies at the center for every 1 stack(s) of Spell Burst Charge consumed. Stacks up to 4 time(s)";
    CHECK(burst({"+3 Max Spell Burst", heart}).hitDps == Approx(plain * (1.0 + 2.0 * 1.48) / 2.0));
    CHECK(burst({"+5 Max Spell Burst", heart}).hitDps == Approx(plain * (1.0 + 3.0 * 1.64) / 2.0));   // 4 at most
    // Prairie Fire (the owner's roll, +26%): the burst's casts hold 0, 1, 2, ... stacks, up to 4, as a Multistrike chain.
    const char* prairie = "+26% additional Hit Damage for skills cast by Spell Burst each time Spell Burst is activated by the "
                          "supported skill. Stacks up to 4 time(s)";
    CHECK(burst({"+3 Max Spell Burst", prairie}).hitDps == Approx(plain * (1.0 + 2.0 * (1.0 + 0.26 * 6.0 / 4.0)) / 2.0));
    CHECK(burst({"+5 Max Spell Burst", prairie}).hitDps == Approx(plain * (1.0 + 3.0 * (1.0 + 0.26 * 14.0 / 6.0)) / 2.0));
    CHECK(burst({prairie}).hitDps == Approx(plain));   // no Spell Burst, no stacks
}

TEST_CASE("Crescent Slash: Flash and Tidewell: Undertow (owner, 2026-12-08)") {
    // Flash: the Finisher deals damage once more for every whole +40% increased Attack Speed, up to 4 times.
    const char* flash = "The Combo Finisher of the supported skill deals damage 1 additional time(s) for every +40% Attack Speed. "
                        "Stacks up to 4 time(s)";
    auto finisher = [](std::initializer_list<const char*> lines) { return componentDps(skillWith("Test Combo", lines), "combo finisher"); };
    CHECK(finisher({"+80% Attack Speed", flash}) == Approx(finisher({"+80% Attack Speed"}) * 3.0));
    CHECK(finisher({"+79% Attack Speed", flash}) == Approx(finisher({"+79% Attack Speed"}) * 2.0));
    CHECK(finisher({"+300% Attack Speed", flash}) == Approx(finisher({"+300% Attack Speed"}) * 5.0));
    // Only the increased lines count.
    CHECK(finisher({"+80% additional Attack Speed", flash}) == Approx(finisher({"+80% additional Attack Speed"})));
    // Undertow: +1 Torrent an eruption for every 2 Terra Charges consumed, up to +2.
    const char* undertow = "+1 erupted Torrent(s) for the supported skill for every 2 stacks of Terra Charge consumed, up to +2";
    auto hits = [&](double charges, bool with) {
        return skillWith("Test Star", with ? std::initializer_list<const char*>{undertow} : std::initializer_list<const char*>{},
                         {{"terra charges consumed", charges}}).hitsPerCast;
    };
    CHECK(hits(1, true) == Approx(hits(1, false)));
    CHECK(hits(2, true) > hits(2, false));
    CHECK(hits(4, true) > hits(2, true));
    CHECK(hits(6, true) == Approx(hits(4, true)));
}

TEST_CASE("Whirlwind Blade: the blade stays 5 s, a hit every 8 frames; Unsheath; every blade falls off (owner's clip, 2026-12-08)") {
    auto run = [](std::initializer_list<const char*> ring, nlohmann::json supports = nlohmann::json::array(),
                  std::optional<bool> bug = std::nullopt) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Whirlwind Blade";
        build["skills"]["active"] = {{{"name", "Whirlwind Blade"}, {"supports", supports}}};
        nlohmann::json lines = nlohmann::json::array();
        for (const char* l : ring) lines.push_back(l);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        BuildState st = loadBuild(gameData(), build);
        if (bug) st.config.flags["whirlwind blade shotgun bug"] = *bug;
        return std::pair{st.main, calculateMainSkillDps(st)};
    };
    const auto [card, plain] = run({});
    CHECK(card.projectiles.stayInterval == Approx(0.25));
    CHECK(card.projectiles.stayDuration == Approx(5.0));
    // 0.25 s rounds up to 8 frames: 18 ticks in 5 s after the flying hit.
    CHECK(plain.hitsPerCast == Approx(19.0));
    // The 5 s stay, then a cast time (1 s here, no Cast Speed); Cast Speed shortens only the cast.
    CHECK(1.0 / plain.castsPerSecond == Approx(6.0));
    CHECK(1.0 / run({"+100% Cast Speed"}).second.castsPerSecond == Approx(5.5));
    // Unsheath: the flying hit only.
    const nlohmann::json unsheath = {nullptr, nullptr, nullptr, nullptr,
                                     {{"name", "Whirlwind Blade: Unsheath (Noble)"}, {"stars", 1},
                                      {"lines", {"+40% additional Hit Damage when the supported skill's Projectiles are flying in the air"}}}};
    CHECK(run({}, unsheath).second.hitsPerCast == Approx(19.4));
    // 3 blades: the flying hits 1 + 2 x 25%, every tick 3 x 25% (the clip); without the bug 1 + 2 x 25% a tick.
    CHECK(run({"+2 Projectile Quantity"}).second.hitsPerCast == Approx(1.5 + 18 * 0.75));
    CHECK(run({"+2 Projectile Quantity"}, nlohmann::json::array(), false).second.hitsPerCast == Approx(1.5 + 18 * 1.5));
    // It never bursts.
    CHECK(run({"+3 Max Spell Burst"}).second.spellBurstsPerSecond == 0.0);
    auto canvas = [](const char* name, std::initializer_list<const char*> lines) {
        nlohmann::json l = nlohmann::json::array();
        for (const char* x : lines) l.push_back(x);
        return nlohmann::json{nullptr, nullptr, nullptr, nullptr, {{"name", name}, {"stars", 1}, {"lines", l}}};
    };
    // Swift Slash: 0.25 + 0.05 s = 9 frames, 16 ticks; with +100% Cast Speed 0.15 s, rounded up to 5 frames: 30 ticks.
    const nlohmann::json swift = canvas("Whirlwind Blade: Swift Slash (Noble)",
                                        {"0.05 s Damage Interval for the supported skill's Projectiles",
                                         "Bonuses and additional bonuses to Cast Speed are also applied to the Damage Interval of the supported skill's Projectiles"});
    CHECK(run({}, swift).second.hitsPerCast == Approx(17.0));
    CHECK(run({"+100% Cast Speed"}, swift).second.hitsPerCast == Approx(31.0));
    // Sharpen: +3.5% for every 0.2 s of the blade's age, its 0.3 s flight counted, up to 25.
    const nlohmann::json sharpen = canvas("Whirlwind Blade: Sharpen (Noble)",
                                          {"For every 0.2s duration of the supported skill's Projectiles, +3.5% additional Hit Damage, stacking up to 25 time(s)"});
    double worth = 1.0 + 0.035 * 1.0;   // the flying hit at 0.3 s: 1 stack
    for (int j = 1; j <= 18; ++j) worth += 1.0 + 0.035 * std::min(25.0, std::floor((0.3 + j * 8.0 / 30.0) / 0.2 + 1e-9));
    CHECK(run({}, sharpen).second.hitsPerCast == Approx(worth));
    // Circling: nothing on the dummy.
    CHECK(run({}, canvas("Whirlwind Blade: Circling (Noble)",
                         {"When the distance between the supported skill's Projectile and the character is less than or equal to 10 m, "
                          "-50% additional Projectile Speed"})).second.hitsPerCast == Approx(19.0));
}

TEST_CASE("Icebound Beam: Frostbitten holds its 8 stacks while the Beam hits (owner, 2026-12-08)") {
    auto run = [](bool frostbitten, std::optional<double> stacks = std::nullopt) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Icebound Beam";
        nlohmann::json supports = nlohmann::json::array();
        if (frostbitten)
            supports = {nullptr, nullptr, nullptr, nullptr,
                        {{"name", "Icebound Beam: Frostbitten (Noble)"}, {"stars", 1},
                         {"lines", {"The supported skill's Beam inflicts 1 stack of debuff that lasts for 1s on enemies on hit, with each "
                                    "stack of debuff additionally increasing the skill's damage by +4.3% . Stacks up to 8 times"}}}};
        build["skills"]["active"] = {{{"name", "Icebound Beam"}, {"supports", supports}}};
        BuildState st = loadBuild(gameData(), build);
        if (stacks) st.config.vars["icebound beam debuff stacks"] = *stacks;
        return calculateMainSkillDps(st);
    };
    const double plain = run(false).hitDps;
    REQUIRE(plain > 0.0);
    // Its card's other fixed lines aside, the stacks: 8 x 4.3% while the Beam keeps hitting; Config lowers them.
    const double full = run(true).hitDps, two = run(true, 2.0).hitDps;
    CHECK(full / two == Approx(1.344 / 1.086));
    CHECK(run(true, 0.0).hitDps * 1.344 == Approx(full));
}

TEST_CASE("Icebound Beam: Chilling Spike adds 4 large blades at the falloff (owner, 2026-12-08)") {
    auto run = [](bool chilling, std::optional<double> hitting = std::nullopt) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Icebound Beam";
        nlohmann::json supports = nlohmann::json::array();
        if (chilling)
            supports = {nullptr, nullptr, nullptr, nullptr,
                        {{"name", "Icebound Beam: Chilling Spike (Noble)"}, {"stars", 1},
                         {"lines", {"-14% additional Hit Damage for the supported skill"}}}};
        build["skills"]["active"] = {{{"name", "Icebound Beam"}, {"supports", supports}}};
        BuildState st = loadBuild(gameData(), build);
        if (hitting) st.config.vars["chilling spike large blades hitting"] = *hitting;
        return calculateMainSkillDps(st);
    };
    const auto plain = run(false), spike = run(true);
    REQUIRE(plain.atMaxPartHitsPerSecond > 0.0);
    // 2 Icy Blades a trip, 4 with the 2 large ones that hit a single dummy; channelling speed is untouched.
    CHECK(spike.atMaxPartHitsPerSecond / plain.atMaxPartHitsPerSecond == Approx(2.0));
    // The card's +20% and -14% aside, the large blades add 2 x 1.1 x falloff Icy Blades a trip: DPS rises past them.
    CHECK(spike.hitDps > plain.hitDps * 1.2 * 0.86);
    // Config sets how many hit, at most the 4 made.
    CHECK(run(true, 0.0).atMaxPartHitsPerSecond == Approx(plain.atMaxPartHitsPerSecond));
    CHECK(run(true, 9.0).atMaxPartHitsPerSecond / plain.atMaxPartHitsPerSecond == Approx(3.0));
    CHECK(run(true, 0.0).hitDps < spike.hitDps);
}

TEST_CASE("Icebound Beam: Ring Blade fires the volley again on a Frozen enemy once a second (owner, 2026-12-08)") {
    auto run = [](bool ring, bool frozen) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Icebound Beam";
        nlohmann::json supports = nlohmann::json::array();
        if (ring)
            supports = {nullptr, nullptr, nullptr, nullptr,
                        {{"name", "Icebound Beam: Ring Blade (Noble)"}, {"stars", 1},
                         {"lines", {"-4% additional damage for the supported skill"}}}};
        build["skills"]["active"] = {{{"name", "Icebound Beam"}, {"supports", supports}}};
        // Frozen at 100 Frostbite Rating (the skill's own Frostbite sets the flag from the rating).
        if (frozen)
            build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                                      {"lines", {"Inflicts Frostbite when dealing Hit Cold Damage", "+90 to Max Frostbite Rating"}}});
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    const auto plain = run(false, false), ring = run(true, false), ringFrozen = run(true, true);
    REQUIRE(plain.atMaxPartHitsPerSecond > 0.0);
    // +1 Projectile Quantity: 3 blades a volley instead of 2.
    CHECK(ring.atMaxPartHitsPerSecond / plain.atMaxPartHitsPerSecond == Approx(1.5));
    // Frozen: one more volley a second at most (the first Beam hit past the 1 s cooldown), 3 blades each.
    const double extraVolleys = (ringFrozen.atMaxPartHitsPerSecond - ring.atMaxPartHitsPerSecond) / 3.0;
    CHECK(extraVolleys > 0.5);
    CHECK(extraVolleys <= 1.0 + 1e-9);
    CHECK(ringFrozen.hitDps > ring.hitDps);
    // Without the support Frozen adds no volleys.
    CHECK(run(false, true).atMaxPartHitsPerSecond == Approx(plain.atMaxPartHitsPerSecond));
}

namespace {
// One active skill with a canvas support in the fifth slot (its saved lines given), Config vars set after loading.
SkillDpsResult canvasRun(const char* skill, const char* support, std::vector<std::string> lines,
                         std::map<std::string, double> vars = {}) {
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["main"] = skill;
    nlohmann::json supports = nlohmann::json::array();
    if (support) supports = {nullptr, nullptr, nullptr, nullptr, {{"name", support}, {"stars", 1}, {"lines", lines}}};
    build["skills"]["active"] = {{{"name", skill}, {"supports", supports}}};
    BuildState st = loadBuild(gameData(), build);
    for (const auto& [k, v] : vars) st.config.vars[k] = v;
    return calculateMainSkillDps(st);
}
} // namespace

TEST_CASE("Path of Flames: Raging Boil sits at its 8 stacks in a fight (owner, 2026-12-08)") {
    const char* sup = "Path of Flames: Raging Boil (Noble)";
    const std::vector<std::string> lines = {
        "+8.5% additional damage for the supported skill for 2s when passing by an Elite while channeling the supported skill. "
        "Stacks up to 8 times"};
    const double full = canvasRun("Path of Flames", sup, lines).dps, two = canvasRun("Path of Flames", sup, lines, {{"raging boil stacks", 2.0}}).dps;
    CHECK(full / two == Approx(1.68 / 1.17));
}

TEST_CASE("Lightning Storm: Surging Thunder counts each storm's own age (owner, 2026-12-08)") {
    const char* sup = "Lightning Storm: Surging Thunder (Magnificent)";
    const std::vector<std::string> lines = {"The supported skill +8% additional Cooldown Recovery Speed"};
    const double plain = canvasRun("Lightning Storm", nullptr, {}).hitsPerCast;
    // A 5 s storm strikes at 0, 0.5, ..., 4.5 s: 0, 2, ..., 18 steps of 0.25 s, 9 on average: +22.5%.
    const SkillDpsResult with = canvasRun("Lightning Storm", sup, lines);
    CHECK(with.hitsPerCast / plain == Approx(1.225));
    // The Area tab: +2.5% base radius a step, +45% at the last strike.
    REQUIRE(with.areas.size() == 2);
    CHECK(with.areas[0].name == "Storm at its widest");
    CHECK(with.areas[0].radius == Approx(with.areas[1].radius * 1.45));
}

TEST_CASE("Lightning Storm: 10 strikes a storm, one storm a cooldown (owner's test, 2026-12-26)") {
    auto run = [](std::initializer_list<const char*> ring) { return quickSupport("Lightning Storm", nullptr, 0, {}, ring); };
    const SkillDpsResult plain = run({});
    CHECK(plain.hitsPerCast == Approx(10.0));
    CHECK(plain.barrageWaves.gap == Approx(16.0 / 30.0));   // on the Dummy (owner's clip, 2027-01-02)
    CHECK(plain.castsPerSecond == Approx(0.5));
    CHECK(plain.dps == Approx(plain.averageHit * 5.0));
    // Cast Speed changes neither the strikes nor the cooldown; Cooldown Recovery Speed and Skill Duration do.
    CHECK(run({"+100% Cast Speed"}).dps == Approx(plain.dps));
    CHECK(run({"+50% Cooldown Recovery Speed"}).castsPerSecond == Approx(0.75));
    CHECK(run({"+50% Skill Effect Duration"}).hitsPerCast == Approx(15.0));
    // A cooldown shorter than the cast: cast as fast as you can (1 a second).
    CHECK(run({"+200% Cooldown Recovery Speed"}).castsPerSecond == Approx(1.0));
    // A charge changes no average; a Cold Start opens with it.
    const SkillDpsResult charged = run({"+1 Max Charges"});
    CHECK(charged.dps == Approx(plain.dps));
    CHECK(charged.openingCasts == 1);
    DummySettings settings;
    settings.seconds = 60.0;
    settings.runs = 200;
    auto cold = [&](const SkillDpsResult& r) {
        DummyPlan plan = preBuffedPlan({r});
        plan.coldStart = true;
        return simulateDummy(plan, settings).span.mean;
    };
    // 30 storms in 60 s and one more; the last two lose their strikes past the end (at 56 s: 8 land, at 58 s: 4).
    CHECK(cold(plain) == Approx(plain.averageHit * (28 * 10 + 8 + 4) / 60.0).epsilon(0.02));
    CHECK(cold(charged) / cold(plain) == Approx(302.0 / 292.0).epsilon(0.01));
    // Raging Storm: 2 Max Spell Burst, a 2 s charge: every cast bursts into 3 storms.
    const char* none = "+0% additional damage for the supported skill";
    const SkillDpsResult raging = quickSupport("Lightning Storm", "Lightning Storm: Raging Storm (Noble)", 4, {none}, {"+2 Max Spell Burst"});
    CHECK(raging.spellBurstsPerSecond == Approx(0.5));
    CHECK(raging.dps == Approx(plain.dps * 3.0));
}

// Their cards: "Cannot support ... Scorching Pulse, Lightning Storm, and Whirlwind Blade" (owner, 2026-12-26).
TEST_CASE("Lightning Storm, Scorching Pulse and Whirlwind Blade are never Tangled") {
    for (const char* skill : {"Lightning Storm", "Scorching Pulse", "Whirlwind Blade"})
        for (const char* support : {"Spell Tangle", "Manifold Entanglement", "Activation Medium: Tangle", "Clockwork Core"}) {
            CAPTURE(skill, support);
            nlohmann::json build = attackBuild(false, false);
            build["skills"]["main"] = skill;
            build["skills"]["active"] = {{{"name", skill}, {"supports", {{{"name", support}, {"level", 20}}}}}};
            CHECK(calculateMainSkillDps(loadBuild(gameData(), build)).tangles == Approx(1.0));
            if (std::string(support) != "Clockwork Core") CHECK(supportFits(gameData().skills, skill, support) == SupportFit::DoesNotFit);
        }
}

// The owner's three clips: a Spell Tangle's cast takes whole 1/30 s frames, rounded up; Clockwork Core's keeps the exact Cast Speed.
TEST_CASE("Spell Tangles cast on whole frames, Clockwork Core's do not (owner's clips, 2026-12-26)") {
    auto buildOf = [](const char* skill, const char* support, const char* speed) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"] = {{{"name", skill}}};
        if (support) build["skills"]["active"][0]["supports"] = {{{"name", support}, {"level", 20}}};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {speed}}});
        return build;
    };
    auto casts = [&](const char* skill, const char* support, const char* speed) {
        return calculateMainSkillDps(loadBuild(gameData(), buildOf(skill, support, speed))).castsPerSecond;
    };
    const char* below = "+114.5% Cast Speed";   // 3.30 a second
    const char* above = "+117.5% Cast Speed";   // 3.35
    CHECK(casts("Chromatic Shot", nullptr, below) == Approx(1.54 * 2.145));
    CHECK(casts("Chromatic Shot", "Spell Tangle", below) == Approx(3.0));
    CHECK(casts("Chromatic Shot", "Spell Tangle", above) == Approx(30.0 / 9.0));
    CHECK(casts("Split Firebolt", "Clockwork Core", "+112.5% Cast Speed") == Approx(1.54 * 2.125));

    // How far the next frame less is, in Cast Speed Bonus (owner, 2026-12-30): 10 frames at 3.30 a second, 9 at 3.333.
    const SkillDpsResult r = calculateMainSkillDps(loadBuild(gameData(), buildOf("Chromatic Shot", "Spell Tangle", below)));
    REQUIRE(r.castBreakpoint);
    CHECK(r.castBreakpoint->frames == 10.0);
    REQUIRE(r.castBreakpoint->toNext);
    CHECK(*r.castBreakpoint->toNext == Approx((30.0 / 9.0 / 1.54 - 2.145) * 100.0));
    CHECK(r.castBreakpoint->spare == Approx((2.145 - 3.0 / 1.54) * 100.0));
    const auto row = std::ranges::find(r.sheet, std::string("To next Cast Speed breakpoint"), &SheetStat::name);
    REQUIRE(row != r.sheet.end());
    CHECK(row->value == "+2% Cast Speed");
    // buildDps leaves it for whoever looks; a skill cast at its exact speed has none.
    {
        const BreakpointLook look;
        CHECK(buildDps(gameData(), buildOf("Chromatic Shot", "Spell Tangle", below)) == Approx(r.dps));
        REQUIRE(look.found);
        CHECK(look.found->frames == 10.0);
    }
    for (const char* support : {static_cast<const char*>(nullptr), "Clockwork Core"}) {
        const SkillDpsResult exact = calculateMainSkillDps(loadBuild(gameData(), buildOf("Chromatic Shot", support, below)));
        CHECK_FALSE(exact.castBreakpoint);
        CHECK(std::ranges::find(exact.sheet, std::string("To next Cast Speed breakpoint"), &SheetStat::name) == exact.sheet.end());
    }
}
TEST_CASE("Voltaic Ripple: Afterwave's second ring adds a second Voltage at 3+ Terra Charges (owner, 2026-12-08)") {
    const char* sup = "Voltaic Ripple: Afterwave (Noble)";
    const std::vector<std::string> lines = {"-34% additional damage for the supported skill"};
    const double three = canvasRun("Voltaic Ripple", nullptr, {}, {{"terra charges consumed", 3.0}}).dps;
    // The second Voltage worth 70% of one by default (the owner's clips), Config sets it.
    CHECK(canvasRun("Voltaic Ripple", sup, lines, {{"terra charges consumed", 3.0}}).dps / three == Approx(1.7 * 0.66));
    CHECK(canvasRun("Voltaic Ripple", sup, lines, {{"terra charges consumed", 3.0}, {"afterwave second voltage share", 1.0}}).dps /
              three == Approx(2.0 * 0.66));
    // Under 3 charges no second ring: only the -34%.
    const double two = canvasRun("Voltaic Ripple", nullptr, {}, {{"terra charges consumed", 2.0}}).dps;
    CHECK(canvasRun("Voltaic Ripple", sup, lines, {{"terra charges consumed", 2.0}}).dps / two == Approx(0.66));
}

TEST_CASE("Shackles of Malice: the explosion replaces the chain's hit, by the Curses on the dummy (owner, 2026-12-09)") {
    auto run = [](const char* support, std::vector<std::string> supLines, std::vector<std::string> lines, double onYou = 0.0) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Shackles of Malice";
        nlohmann::json supports = nlohmann::json::array();
        if (support) supports = {nullptr, nullptr, nullptr, nullptr, {{"name", support}, {"stars", 1}, {"lines", supLines}}};
        build["skills"]["active"] = {{{"name", "Shackles of Malice"}, {"supports", supports}}};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        BuildState st = loadBuild(gameData(), build);
        // The explosion alone: without the curse's own damage taken.
        for (Mod& m : st.mods.mutableMods())
            if (m.effectStat == "CurseEffect") m.value = 0.0;
        if (onYou > 0.0) st.config.vars["curses affecting you"] = onYou;
        return calculateMainSkillDps(st);
    };
    const char* timid = "Triggers Lv. 20 Timid Curse upon dealing damage to enemies. Cooldown: 0.2 s";
    const char* slow = "Triggers Lv. 20 Timid Curse upon dealing damage to enemies. Cooldown: 5 s";
    const char* vulnerable = "Triggers Lv. 20 Vulnerability Curse upon dealing damage to enemies. Cooldown: 0.2 s";
    const char* two = "You can cast 1 additional Curses";
    const double chain = run(nullptr, {}, {}).dps;
    const SkillDpsResult one = run(nullptr, {}, {timid});
    CHECK(one.dps / chain == Approx(1.25));
    CHECK(run(nullptr, {}, {timid, vulnerable, two}).dps / chain == Approx(1.25 * 1.25));
    // Past the curse limit only the kept ones count.
    CHECK(run(nullptr, {}, {timid, vulnerable}).dps / chain == Approx(1.25));
    // Stripped by each explosion, a Curse that comes back every 5 s counts on one cast in 5 s; Vendetta keeps it (5 s).
    const double casts = one.castsPerSecond;
    REQUIRE(casts > 0.3);
    CHECK(run(nullptr, {}, {slow}).dps / chain == Approx(1.0 + 0.25 / (5.0 * casts)));
    const char* vendetta = "Shackles of Malice: Vendetta (Magnificent)";
    CHECK(run(vendetta, {}, {slow}).dps / run(vendetta, {}, {}).dps == Approx(1.25));
    // Spite: nothing by default, and only on the explosion.
    const char* spite = "Shackles of Malice: Spite (Noble)";
    const std::vector<std::string> line = {
        "When the chain hits and explodes, the explosion deals +9.0% additional Hit Damage (multiplies) for every Curse affecting you"};
    CHECK(run(spite, line, {timid}).dps / chain == Approx(1.25));
    CHECK(run(spite, line, {timid}, 2.0).dps / chain == Approx(1.25 * 1.09 * 1.09));
    CHECK(run(spite, line, {}, 2.0).dps / chain == Approx(1.0));
}

TEST_CASE("Sparkle's hits a cast by distance and Projectile Speed (owner's clips, 2026-12-09)") {
    auto hits = [](const char* support, double metres) {
        return canvasRun("Sparkle", support, {}, {{"metres from the dummy", metres}}).hitsPerCast;
    };
    CHECK(hits(nullptr, 4.5) == Approx(2.0));
    CHECK(hits(nullptr, 7.35) == Approx(3.0));
    CHECK(hits(nullptr, 8.47) == Approx(4.0));
    CHECK(hits("Slow Projectile", 6.13) == Approx(5.0));
    CHECK(hits("Slow Projectile", 4.63) == Approx(6.0));
    CHECK(hits(nullptr, 7.6) == Approx(5.0));   // predicted, then seen
    // Unset: where it hits most.
    CHECK(canvasRun("Sparkle", nullptr, {}).hitsPerCast == Approx(5.0));
    CHECK(canvasRun("Sparkle", "Slow Projectile", {}).hitsPerCast == Approx(6.0));
    CHECK(canvasRun("Sparkle", nullptr, {}, {{"sparkle hits a cast", 2.0}}).hitsPerCast == Approx(2.0));
}

// Owner's clip, 2026-12-09 (Static Electricity, ~7.6 m): 4 hits a cast, and in two of six casts 5 more from a still one.
TEST_CASE("Sparkle's supports: Static Electricity, Strobe and Magnetic Field (owner, 2026-12-09)") {
    auto run = [](const char* support, std::vector<std::string> lines, double metres, std::map<std::string, double> vars = {}) {
        vars["metres from the dummy"] = metres;
        return canvasRun("Sparkle", support, lines, vars).hitsPerCast;
    };
    const char* still = "Sparkle: Static Electricity (Noble)";
    const std::string chance = "When a Projectile of the supported skill vanishes, +36% chance to generate a stationary Projectile "
                               "where the Projectile vanished. The new Projectile will not trigger this effect again";
    CHECK(run(still, {chance}, 7.6) == Approx(4.0 + 0.36 * 5.0));
    // Out of the still one's reach; the shorter flight costs the close hits nothing.
    CHECK(run(still, {chance}, 4.5) == Approx(2.0));
    const char* strobe = "Sparkle: Strobe (Noble)";
    CHECK(run(strobe, {"+7% additional damage for the supported skill"}, 7.6) > 5.0);
    CHECK(parseModLine("-0.1 s Chain Lightning Release Interval for the supported skill's Projectiles").inert);
    const char* field = "Sparkle: Magnetic Field (Magnificent)";
    const std::string five = "+4 Projectile Quantity", dmg = "+30% additional damage for the supported skill";
    CHECK(run(field, {dmg}, 7.6) == Approx(5.0));
    CHECK(run(field, {dmg, five}, 7.6) == Approx(5.0 * (1.0 + 2.0 * 0.36 * 0.8)));
    CHECK(run(field, {dmg, five}, 7.6, {{"projectiles hitting the dummy", 5.0}}) == Approx(5.0 * (1.0 + 4.0 * 0.36 * 0.8)));
}

TEST_CASE("Blazing Bullet: Fiery Blast's debuff on the Blazing Explosion, 8 stacks in a fight (owner, 2026-12-08)") {
    const char* sup = "Blazing Bullet: Fiery Blast (Magnificent)";
    const std::vector<std::string> lines = {
        "-20% additional Projectile Damage for the supported skill",
        "For every stack of debuff an enemy has, +11.0% additional Hit Damage dealt to that enemy by the supported skill's explosions"};
    // Bomb and explosion deal the same; the debuff scales the explosion only: (1 + 1.88) / (1 + 1) at 8 stacks.
    const double none = canvasRun("Blazing Bullet", sup, lines, {{"fiery blast debuff stacks", 0.0}}).dps;
    CHECK(canvasRun("Blazing Bullet", sup, lines).dps / none == Approx(2.88 / 2.0));
}

// A tester's v0.12.2 report (2026-12-09).
namespace {
nlohmann::json plainBuild(const std::string& main, nlohmann::json others = nlohmann::json::array()) {
    nlohmann::json active = nlohmann::json::array({{{"name", main}, {"level", 20}, {"supports", nlohmann::json::array()}}});
    for (auto& o : others) active.push_back(o);
    return {{"schema", 1},
            {"character_level", 90},
            {"items", nlohmann::json::array({{{"slot", "Main Hand"}, {"name", "Test Weapon"},
                                              {"lines", {"100 - 100 Physical Damage", "1.50 Attack Speed", "500 Critical Strike Rating"}}}})},
            {"skills", {{"main", main}, {"active", active}}}};
}
SkillDpsResult runBuild(nlohmann::json build, std::initializer_list<const char*> lines = {}) {
    build["items"].push_back({{"slot", "Gloves"}, {"name", "Test Gloves"}, {"lines", lines}});
    return calculateMainSkillDps(loadBuild(gameData(), build));
}
} // namespace

TEST_CASE("Additional damage for Main-Hand Weapons counts on the weapon itself, as on other gear") {
    const char* line = "+60% additional damage for Main-Hand Weapons";
    nlohmann::json build = plainBuild("Frost Spike");
    const double plain = runBuild(build).dps, gloves = runBuild(build, {line}).dps;
    build["items"][0]["lines"].push_back(line);
    CHECK(gloves == Approx(plain * 1.6));
    CHECK(runBuild(build).dps == Approx(gloves));
}

TEST_CASE("Archery Bond's fixed Projectile Quantity takes no Empower Effect and no uptime") {
    const nlohmann::json bond = {{"name", "Archery Bond"}, {"level", 20}, {"supports", nlohmann::json::array()}};
    const nlohmann::json build = plainBuild("Chromatic Shot", nlohmann::json::array({bond}));
    CHECK(runBuild(plainBuild("Chromatic Shot")).projectiles == Approx(3.0));
    CHECK(runBuild(build).projectiles == Approx(1.0));
    CHECK(runBuild(build, {"+60% Empower Skill Effect"}).projectiles == Approx(1.0));
    // Up half of the time: 1 projectile then, 3 the rest (ASSUMED: averaged).
    CHECK(runBuild(build, {"-50% Skill Effect Duration"}).projectiles == Approx(2.0));
}

TEST_CASE("Clockwork Core does not tangle True Flame Immolation") {
    nlohmann::json build = plainBuild("True Flame Immolation");
    const char *burst = "+3 Max Spell Burst", *speed = "+100% Spell Burst Charge Speed";
    const double bursts = runBuild(build, {burst, speed}).spellBurstsPerSecond;
    CHECK(bursts > 0.0);
    build["skills"]["active"][0]["supports"].push_back({{"name", "Clockwork Core"}});
    const BuildState b = loadBuild(gameData(), build);
    CHECK_FALSE(b.main.clockworkCore);
    CHECK_FALSE((b.main.tags & bit(SkillTag::Tangle)) != 0);
    CHECK(runBuild(build, {burst, speed}).spellBurstsPerSecond == Approx(bursts));
}

TEST_CASE("Attack Sentries and Empower Sentries are Sentries near the enemy too") {
    const char* line = "+45% additional damage taken by enemies in proximity to Sentries";
    auto gain = [&](nlohmann::json others) {
        const nlohmann::json build = plainBuild("Split Shot", std::move(others));
        return runBuild(build, {line}).dps / runBuild(build).dps;
    };
    const nlohmann::json motionless = nlohmann::json::array({{{"name", "Activation Medium: Motionless"}}});
    CHECK(gain(nlohmann::json::array()) == Approx(1.0));
    for (const char* sentry : {"Flame Core", "Arrow Einherjar"})
        CHECK(gain(nlohmann::json::array({{{"name", sentry}, {"level", 20}, {"supports", motionless}}})) == Approx(1.45));
    CHECK(gain(nlohmann::json::array({{{"name", "Archery Bond"}, {"level", 20}, {"supports", nlohmann::json::array()}}})) == Approx(1.45));
}

TEST_CASE("Minions' Double Damage chance is in the result") {
    const nlohmann::json build = plainBuild("Summon Machine Guard");
    const SkillDpsResult r = runBuild(build, {"+50% chance for Minions to deal Double Damage"});
    CHECK(r.doubleDamageChance == Approx(0.5));
    CHECK(r.dps == Approx(runBuild(build).dps * 1.5));
}

// The same active skill in two slots (owner, 2026-12-22, issue 26: "auras can't be double equipped but active skills can,
// although something like 2 empower skills that are the same won't double apply their effects").
namespace {

// attackData() with two supports of plain additional damage.
GameData copiesData() {
    GameData data = attackData();
    for (const auto& [name, percent] : {std::pair{"Test Fifty", 50}, {"Test Hundred", 100}}) {
        nlohmann::json levels = nlohmann::json::array();
        for (int i = 1; i <= 40; ++i)
            levels.push_back({{"level", i}, {"text", {"+" + std::to_string(percent) + "% additional damage for the supported skill"}}});
        data.skills[name] = {{"name", name}, {"tags", {"Support"}}, {"stats", nlohmann::json::object()}, {"levels", levels}};
    }
    for (const char* name : {"Aim", "Thunder Spike", "Bull's Rage"}) data.skills[name] = gameData().skills[name];
    data.indexSkills();
    return data;
}

nlohmann::json slotOf(const char* name, std::initializer_list<const char*> supports, int level = 20) {
    nlohmann::json slot = {{"name", name}, {"level", level}, {"supports", nlohmann::json::array()}};
    for (const char* s : supports) slot["supports"].push_back({{"name", s}, {"level", 20}});
    return slot;
}

} // namespace

TEST_CASE("Two copies of an active skill keep their own supports, level and Full DPS part (owner, 2026-12-22)") {
    const GameData data = copiesData();
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["active"] = {slotOf("Test Strike", {"Test Fifty"}), slotOf("Test Strike", {"Test Hundred"}, 10)};
    build["skills"]["active"][1]["full_dps"] = true;
    nlohmann::json one = build, other = build;
    one["skills"]["active"] = nlohmann::json::array({build["skills"]["active"][0]});
    other["skills"]["active"] = nlohmann::json::array({build["skills"]["active"][1]});
    const double first = buildDps(data, one), second = buildDps(data, other);
    REQUIRE(first != Approx(second));

    const BuildState state = loadBuild(data, build);
    CHECK(state.main.level == 20);
    CHECK(state.skillLevels.at("Test Strike") == 20);
    CHECK(state.skillLevels.at("Test Strike (2)") == 10);
    CHECK(state.skillLevels.contains("Test Strike|Test Fifty"));
    CHECK_FALSE(state.skillLevels.contains("Test Strike|Test Hundred"));
    CHECK(calculateMainSkillDps(state).dps == Approx(first));

    const FullDpsResult full = calculateFullDps(data, build);
    REQUIRE(full.parts.size() == 2);
    CHECK(full.parts[1].skill == "Test Strike (2)");
    CHECK(full.parts[0].dps == Approx(first));
    CHECK(full.parts[1].dps == Approx(second));
    CHECK(full.dps == Approx(first + second));
    // Unticked, the second copy adds nothing.
    build["skills"]["active"][1].erase("full_dps");
    CHECK(buildDps(data, build) == Approx(first));

    // Neither is the main skill: a part each.
    build["skills"]["active"] = {slotOf("Test Shot", {}), slotOf("Test Strike", {"Test Fifty"}), slotOf("Test Strike", {"Test Hundred"})};
    build["skills"]["main"] = "Test Shot";
    build["skills"]["active"][1]["full_dps"] = build["skills"]["active"][2]["full_dps"] = true;
    const FullDpsResult three = calculateFullDps(data, build);
    REQUIRE(three.parts.size() == 3);
    CHECK(three.parts[1].skill == "Test Strike");
    CHECK(three.parts[2].skill == "Test Strike (2)");
    CHECK(three.parts[2].dps == Approx(three.parts[1].dps * 2.0 / 1.5));
    CHECK(three.dps == Approx(three.parts[0].dps + three.parts[1].dps + three.parts[2].dps));
}

TEST_CASE("Two copies of a skill named in the engine: both are that skill (Thunder Spike, issue 26)") {
    const GameData data = copiesData();
    CHECK(data.skill("Thunder Spike (2)") == data.skill("Thunder Spike"));
    CHECK(data.skill("No Such Skill (2)") == nullptr);
    CHECK(baseSkillName("Thunder Spike (12)") == "Thunder Spike");
    CHECK(baseSkillName("Thunder Spike: X (Noble)") == "Thunder Spike: X (Noble)");
    CHECK(baseSkillName("(2)") == "(2)");
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["main"] = "Thunder Spike";
    build["skills"]["active"] = {slotOf("Thunder Spike", {}), nullptr, slotOf("Thunder Spike", {})};
    build["skills"]["active"][2]["full_dps"] = true;
    const FullDpsResult full = calculateFullDps(data, build);
    REQUIRE(full.parts.size() == 2);
    CHECK(full.parts[1].skill == "Thunder Spike (2)");
    CHECK(full.parts[0].dps > 0.0);
    CHECK(full.parts[1].dps == Approx(full.parts[0].dps));
}

TEST_CASE("A second Hammer of Ash keeps its Ember rule (issue 26)") {
    const GameData data = gameData();
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["main"] = "Hammer of Ash";
    build["skills"]["active"] = {slotOf("Hammer of Ash", {}), slotOf("Hammer of Ash", {})};
    build["skills"]["active"][1]["full_dps"] = true;
    const FullDpsResult full = calculateFullDps(data, build);
    REQUIRE(full.parts.size() == 2);
    CHECK(full.parts[0].dps > 0.0);
    CHECK(full.parts[1].dps == Approx(full.parts[0].dps));
    build["skills"]["main"] = "Hammer of Ash (2)";
    CHECK(loadBuild(data, build).main.projectiles.embersOnTarget);
}

TEST_CASE("Two copies of an Empower Skill, Warcry or Curse apply once (owner, 2026-12-22)") {
    const GameData data = copiesData();
    auto with = [&](const char* skill, int copies, const nlohmann::json& secondSlot = nullptr) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Shot";
        build["skills"]["active"] = nlohmann::json::array({slotOf("Test Shot", {})});
        for (int i = 0; i < copies; ++i) build["skills"]["active"].push_back(slotOf(skill, {}));
        if (!secondSlot.is_null()) build["skills"]["active"].push_back(secondSlot);
        return loadBuild(data, build);
    };
    const double none = calculateMainSkillDps(with("Aim", 0)).dps;
    for (const char* skill : {"Aim", "Bull's Rage", "Timid"}) {
        INFO(skill);
        const BuildState twice = with(skill, 2);
        CHECK(calculateMainSkillDps(twice).dps == Approx(calculateMainSkillDps(with(skill, 1)).dps));
        CHECK(std::ranges::count_if(twice.lines, [&](const LineReport& l) {
                  return l.source == "Skill: " + std::string(skill) + " (2)" && l.error.starts_with("inactive: another copy");
              }) == 1);
    }
    const double aimed = calculateMainSkillDps(with("Aim", 1)).dps;
    CHECK(aimed != Approx(none));
    CHECK(calculateMainSkillDps(with("Timid", 1)).dps > none);
    CHECK(with("Timid", 2).curses.size() == 1);
    // The stronger effect counts, whichever slot it is in (owner, 2026-12-22: "Have the stronger effect apply").
    const nlohmann::json low = slotOf("Aim", {}, 1), high = slotOf("Aim", {}, 20);
    auto pair = [&](const nlohmann::json& first, const nlohmann::json& second) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Shot";
        build["skills"]["active"] = nlohmann::json::array({slotOf("Test Shot", {}), first, second});
        return loadBuild(data, build);
    };
    const double lowAim = calculateMainSkillDps(with("Aim", 0, low)).dps;
    REQUIRE(lowAim < aimed);
    CHECK(calculateMainSkillDps(pair(high, low)).dps == Approx(aimed));
    const BuildState raised = pair(low, high);
    CHECK(calculateMainSkillDps(raised).dps == Approx(aimed));
    CHECK(raised.slotNames == std::vector<std::string>{"Test Shot", "Aim (2)", "Aim"});
    CHECK(raised.skillLevels.at("Aim") == 20);
    CHECK(raised.skillLevels.at("Aim (2)") == 1);
    // A copy that nothing casts gives nothing, so the other counts even at a lower level.
    nlohmann::json idle = high;
    idle["hand_cast"] = false;
    for (const BuildState& state : {pair(idle, low), pair(low, idle)}) CHECK(calculateMainSkillDps(state).dps == Approx(lowAim));
    // "For every Active Empower Skill equipped": two copies are one, two different skills two (owner, 2026-12-22: "It counts
    // as 1 because ... using one then using the other would override the first one"). ASSUMED: a Curse's copies too.
    auto equipped = [](const BuildState& state, const char* kind) {
        return state.config.vars.at("active " + std::string(kind) + " skill equipped");
    };
    CHECK(equipped(with("Aim", 1), "empower") == 1.0);
    CHECK(equipped(with("Aim", 2), "empower") == 1.0);
    CHECK(equipped(with("Aim", 1, slotOf("Bull's Rage", {})), "empower") == 2.0);
    CHECK(equipped(with("Aim", 2, slotOf("Bull's Rage", {})), "empower") == 2.0);
    CHECK(equipped(with("Timid", 2), "curse") == 1.0);
}

TEST_CASE("Of two unequal copies the one with the higher average effect counts, for the whole fight (owner, 2026-12-22)") {
    GameData data = copiesData();
    for (const char* name : {"Fearless Warcry", "Concentration Warcry", "Ice Bond", "Timid", "Frost Shield"}) data.skills[name] = gameData().skills[name];
    // Curse Effect and Cooldown Recovery Speed for one skill, as canvas supports give them.
    for (const auto& [name, line] : {std::pair{"Test Curse Effect", "+100% Curse Effect for the supported skill"},
                                     {"Test Recovery", "+30% Cooldown Recovery Speed for the supported skill"}}) {
        nlohmann::json levels = nlohmann::json::array();
        for (int i = 1; i <= 40; ++i) levels.push_back({{"level", i}, {"text", {line}}});
        data.skills[name] = {{"name", name}, {"tags", {"Support"}}, {"stats", nlohmann::json::object()}, {"levels", levels}};
    }
    data.indexSkills();
    auto load = [&](std::vector<nlohmann::json> others) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Shot";
        build["skills"]["active"] = nlohmann::json::array({slotOf("Test Shot", {})});
        for (const auto& s : others) build["skills"]["active"].push_back(s);
        return loadBuild(data, build);
    };
    // Which slot's copy counts: the one that has the plain name.
    auto counts = [&](const nlohmann::json& first, const nlohmann::json& second) {
        const BuildState state = load({first, second});
        return state.slotNames[1] == first.value("name", "") ? 1 : 2;
    };

    SECTION("uptime makes up for level: 5.4% up 45% of the time over 5.9% up 38%") {
        const nlohmann::json bare = slotOf("Fearless Warcry", {}, 20), quick = slotOf("Fearless Warcry", {"Concentration Warcry"}, 15);
        CHECK(counts(bare, quick) == 2);
        CHECK(counts(quick, bare) == 1);
        // Its own uptime counts, not the two together.
        const BuildState both = load({bare, quick}), alone = load({quick});
        REQUIRE(both.buffUptimes.size() == 1);
        CHECK(both.buffUptimes[0].uptime == Approx(alone.buffUptimes[0].uptime));
        // Too low a level is not made up for.
        CHECK(counts(bare, slotOf("Fearless Warcry", {"Concentration Warcry"}, 1)) == 1);
    }
    SECTION("effect supports make up for level") {
        const nlohmann::json bare = slotOf("Timid", {}, 20), boosted = slotOf("Timid", {"Test Curse Effect"}, 15);
        CHECK(counts(bare, boosted) == 2);
        const BuildState both = load({bare, boosted});
        CHECK(both.curses == std::vector<std::string>{"Timid"});
        CHECK(calculateMainSkillDps(both).dps == Approx(calculateMainSkillDps(load({boosted})).dps));
        // A curse's uptime counts too: Timid at tlidb's 8 s cooldown (0.5 s in game), 5 s long.
        data.skills["Timid"]["stats"]["Cooldown"] = "8 s";
        CHECK(counts(bare, slotOf("Timid", {"Test Recovery"}, 19)) == 2);
        CHECK(counts(bare, slotOf("Timid", {}, 19)) == 1);
    }
    SECTION("equal averages: the higher level, then the first slot") {
        CHECK(counts(slotOf("Aim", {}), slotOf("Aim", {"Test Fifty"})) == 1);
    }
    SECTION("a Defensive Skill nothing casts leaves its effect to a lower-level copy") {
        nlohmann::json idle = slotOf("Frost Shield", {}, 20);
        idle["hand_cast"] = false;
        CHECK(counts(idle, slotOf("Frost Shield", {}, 5)) == 2);
        CHECK(counts(slotOf("Frost Shield", {}, 5), slotOf("Frost Shield", {}, 20)) == 2);
    }
    SECTION("the main skill's own copy gets no preference; its damage stays its own") {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Ice Bond";
        build["skills"]["active"] = nlohmann::json::array({slotOf("Ice Bond", {}, 5), slotOf("Ice Bond", {}, 20)});
        const BuildState state = loadBuild(data, build);
        CHECK(state.slotNames == std::vector<std::string>{"Ice Bond", "Ice Bond (2)"});
        CHECK(state.main.level == 5);
        auto gives = [](const BuildState& s, const std::string& source) {
            return std::ranges::any_of(s.lines, [&](const LineReport& l) {
                return l.source == source && l.line.find("against Frostbitten enemies") != std::string::npos;
            });
        };
        CHECK_FALSE(gives(state, "Skill: Ice Bond"));
        CHECK(gives(state, "Empower: Ice Bond (2)"));
        CHECK(calculateMainSkillDps(state).dps > 0.0);
        build["config"]["vars"]["ice bond uptime"] = 0.25;   // Config names the skill, not the copy
        CHECK(loadBuild(data, build).buffUptimes.at(0).uptime == Approx(0.25));
        // The other way round the main skill's own counts.
        std::swap(build["skills"]["active"][0]["level"], build["skills"]["active"][1]["level"]);
        const BuildState own = loadBuild(data, build);
        CHECK(gives(own, "Skill: Ice Bond"));
        CHECK_FALSE(gives(own, "Empower: Ice Bond (2)"));
    }
}

TEST_CASE("Two Blizzards: the debuff on the card applies once (owner, 2026-12-22)") {
    GameData data = copiesData();
    data.skills["Blizzard"] = gameData().skills["Blizzard"];
    data.indexSkills();
    auto debuffs = [&](int copies) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Shot";
        build["skills"]["active"] = nlohmann::json::array({slotOf("Test Shot", {})});
        for (int i = 0; i < copies; ++i) build["skills"]["active"].push_back(slotOf("Blizzard", {}));
        const BuildState state = loadBuild(data, build);
        return std::ranges::count_if(state.lines, [](const LineReport& l) { return l.line.find("additional cold damage") != std::string::npos; });
    };
    REQUIRE(debuffs(1) == 1);
    CHECK(debuffs(2) == 1);
}

// The owner's example (2026-12-22): "1 thunder spike, if used, for example, to apply num with num support and tremble, and
// then one other thunder spike that is used for damage with actual damage supports, should work as expected", by "similar
// rules to having 2 different skills that can damage". The different skill here is Thunder Spike's own card under another
// name, so every number must match.
TEST_CASE("A Numb and Tremble Thunder Spike beside a damage one works as two different skills do (owner, 2026-12-22)") {
    GameData data = copiesData();
    data.skills["Twin Spike"] = data.skills["Thunder Spike"];
    data.skills["Twin Spike"]["name"] = "Twin Spike";
    for (const char* name : {"Thunder Spike: Numb (Magnificent)", "Thunder Spike: Tremble (Noble)"}) data.skills[name] = gameData().skills[name];
    data.indexSkills();
    const nlohmann::json numb = {{"name", "Thunder Spike: Numb (Magnificent)"}, {"stars", 1},
                                 {"lines", {"20% chance to inflict 1 stack of Numbed on enemies within a 10m radius when the supported skill's Shadows hit an enemy"}}};
    const nlohmann::json tremble = {{"name", "Thunder Spike: Tremble (Noble)"}, {"stars", 1},
                                    {"lines", {"The supported skill gains a buff on Critical Strike: +70% Numbed Effect for 2 s"}}};
    // `numbFirst`: the Numb copy is the main skill; `twin`: the second slot holds Twin Spike instead of a second copy.
    auto with = [&](bool numbFirst, bool twin, bool withTremble, int extraStacks, bool ticked = true) {
        nlohmann::json number = slotOf("Thunder Spike", {}), damage = slotOf("Thunder Spike", {"Test Fifty", "Test Hundred"});
        number["supports"].push_back(numb);
        if (withTremble) number["supports"].push_back(tremble);
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Thunder Spike";
        build["skills"]["active"] = nlohmann::json::array({numbFirst ? number : damage, numbFirst ? damage : number});
        if (twin) build["skills"]["active"][1]["name"] = "Twin Spike";
        if (ticked) build["skills"]["active"][1]["full_dps"] = true;
        nlohmann::json lines = {"Inflicts Numbed when dealing Hit Lightning Damage", "+2 Shadow Quantity", "+100% chance to deal Critical Strike"};
        if (extraStacks > 0) lines.push_back("Inflicts " + std::to_string(extraStacks) + " additional stack(s) of Numbed");
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        return build;
    };
    for (const bool numbFirst : {false, true})
        for (const int extra : {0, 9}) {   // 9 more a hit: past the 10 the dummy holds
            INFO("Numb copy first " << numbFirst << ", additional stacks " << extra);
            const FullDpsResult copies = calculateFullDps(data, with(numbFirst, false, true, extra));
            const FullDpsResult skills = calculateFullDps(data, with(numbFirst, true, true, extra));
            REQUIRE(copies.parts.size() == 2);
            REQUIRE(skills.parts.size() == 2);
            CHECK(copies.parts[1].skill == "Thunder Spike (2)");
            for (int i = 0; i < 2; ++i) {
                CHECK(copies.parts[i].dps > 0.0);
                CHECK(copies.parts[i].dps == Approx(skills.parts[i].dps));
                CHECK(copies.parts[i].result.ownNumbStacks == Approx(skills.parts[i].result.ownNumbStacks));
                CHECK(copies.parts[i].result.ownNumbPerStack == Approx(skills.parts[i].result.ownNumbPerStack));
            }
            // Tremble raises only its own copy's stacks.
            const SkillDpsResult& numbing = copies.parts[numbFirst ? 0 : 1].result;
            const SkillDpsResult& damaging = copies.parts[numbFirst ? 1 : 0].result;
            CHECK(numbing.ownNumbPerStack > 5.0);
            CHECK(damaging.ownNumbPerStack == Approx(5.0));
        }
    // The damage copy gains from the other's Tremble, and from its Numb at all only while that one is used (ticked).
    auto damageHit = [&](bool withTremble, bool ticked) {
        return calculateMainSkillDps(loadBuild(data, with(false, false, withTremble, 0, ticked))).hitDps;
    };
    CHECK(damageHit(true, true) > damageHit(false, true));
    CHECK(damageHit(false, true) > damageHit(false, false));
    const BuildState state = loadBuild(data, with(false, false, true, 0));
    REQUIRE(state.fullDpsNumbed.size() == 1);
    CHECK(state.fullDpsNumbed[0].skill == "Thunder Spike (2)");
    CHECK(state.fullDpsNumbed[0].perStack > 5.0);
    CHECK_FALSE(state.skillLevels.contains("Thunder Spike (2)|Test Hundred"));
}

// The coverage pass of 2026-12-23: meanings from the cards and tlidb's hovers.
TEST_CASE("Turmoil Burst: +17% additional damage taken from the skill, more per Spell Burst charge consumed recently") {
    auto run = [](const char* support, std::initializer_list<const char*> ring) { return quickSupport("Chain Lightning", support, 0, {}, ring); };
    const char* fast = "+300% Spell Burst Charge Speed";
    const SkillDpsResult plain = run(nullptr, {"+4 Max Spell Burst", fast}), burst = run("Turmoil Burst", {"+4 Max Spell Burst", fast});
    describe(burst);
    REQUIRE(plain.spellBurstsPerSecond > 1.0 / 6.0);
    REQUIRE(plain.spellBurstsPerSecond * 4.0 * 4.0 > 6.0);   // the 6-stack cap
    CHECK(burst.spellBurstsPerSecond == Approx(plain.spellBurstsPerSecond));
    CHECK(burst.dps / plain.dps == Approx(1.0 + 0.17 * 1.6));
    // Fewer charges than the cap: the average count, fractions and all.
    const SkillDpsResult one = run(nullptr, {"+1 Max Spell Burst"}), oneUp = run("Turmoil Burst", {"+1 Max Spell Burst"});
    const double stacks = std::min(6.0, one.spellBurstsPerSecond * 4.0), up = std::min(1.0, 6.0 * one.spellBurstsPerSecond);
    CHECK(oneUp.dps / one.dps == Approx(1.0 + 0.17 * (1.0 + 0.1 * stacks) * up));
    // Nothing without Spell Burst.
    CHECK(run("Turmoil Burst", {}).dps == Approx(run(nullptr, {}).dps));
}

TEST_CASE("Blazing Scorch: Ablaze is +15% additional Fire Damage taken from the skill that Ignites, x1.16 on one enemy") {
    auto run = [](const char* support, std::initializer_list<const char*> ring) { return quickSupport("Fire Burst", support, 0, {}, ring); };
    const char* ignites = "+100% Ignite chance";
    const char* base = "Adds 10 - 10 Base Ignite Damage";
    CHECK(run("Blazing Scorch", {ignites, base}).hitDps / run(nullptr, {ignites, base}).hitDps == Approx(1.0 + 0.15 * 1.16));
    CHECK(run("Blazing Scorch", {}).hitDps == Approx(run(nullptr, {}).hitDps));
}

TEST_CASE("Frostbloom: +10% Critical Strike Rating per point of the enemy's Frostbite Rating past 100, up to +100%") {
    auto crit = [](const char* support, double rating) {
        return quickSupport("Ice Shot", support, 0, {}, {"Inflicts Frostbite when dealing Cold Damage"},
                            {{"flags", nlohmann::json::array({"frostbitten"})}, {"flags_off", nlohmann::json::array({"frozen"})},
                             {"vars", {{"frostbite rating", rating}}}}).critChance;
    };
    const double none = crit(nullptr, 120.0);
    REQUIRE(none > 0.0);
    CHECK(crit("Frostbloom", 100.0) == Approx(none));
    CHECK(crit("Frostbloom", 105.0) / none == Approx(1.5));
    CHECK(crit("Frostbloom", 110.0) / none == Approx(2.0));
    CHECK(crit("Frostbloom", 120.0) / none == Approx(2.0));
}

TEST_CASE("Blazing Bullet: +7% additional damage per Penetration, Ignition Point past +120% Skill Area") {
    // The card's own +2 Penetrations are in both: (1 + 7% x 5) / (1 + 7% x 2).
    const double plain = canvasRun("Blazing Bullet", nullptr, {}).dps;
    CHECK(quickSupport("Blazing Bullet", nullptr, 0, {}, {"+3 Projectile Penetration(s)"}).dps / plain == Approx(1.35 / 1.14));
    const char* sup = "Blazing Bullet: Ignition Point (Noble)";
    const char* line = "+50% additional damage for the supported skill when the bonus and additional bonus to Skill Area reach at least 120%";
    const char* none = "+0% additional damage for the supported skill";
    auto ratio = [&](std::initializer_list<const char*> ring) {
        return quickSupport("Blazing Bullet", sup, 4, {line}, ring).dps / quickSupport("Blazing Bullet", sup, 4, {none}, ring).dps;
    };
    CHECK(ratio({"+119% Skill Area"}) == Approx(1.0));
    CHECK(ratio({"+120% Skill Area"}) == Approx(1.5));
    CHECK(ratio({"+60% Skill Area", "+40% additional Skill Area"}) == Approx(1.5));   // 1.6 x 1.4 = +124%
}

TEST_CASE("Moon Strike: Lunar Eclipse: +1% additional damage per 100 Mana sealed, up to its cap") {
    const char* sup = "Moon Strike: Lunar Eclipse (Noble)";
    const char* seal = "When the supported skill is installed, seal 10% Max Mana";
    const char* line = "For every 100 Mana sealed, +1% additional damage for the supported skill, up to +60% additional damage";
    auto ratio = [&](const char* mana) {
        const SkillDpsResult with = quickSupport("Moon Strike", sup, 4, {seal, line}, {mana});
        const double sealed = with.defences.sealedMana;
        INFO("sealed " << sealed);
        REQUIRE(sealed == Approx(with.defences.maxMana * 0.1));
        CHECK(with.dps / quickSupport("Moon Strike", sup, 4, {seal}, {mana}).dps ==
              Approx(1.0 + std::min(60.0, std::floor(sealed / 100.0 + 1e-9)) / 100.0));
        return sealed;
    };
    CHECK(ratio("+20000 Max Mana") < 6000.0);
    CHECK(ratio("+90000 Max Mana") > 6000.0);
}

TEST_CASE("Blind sources put Blind on the dummy: Blinding Bracers, Kismet: Hawk") {
    auto dps = [](const char* skill, std::initializer_list<const char*> ring) { return quickSupport(skill, nullptr, 0, {}, ring).dps; };
    const char* more = "+20% additional damage to Blinded enemies";
    const char* hawk = "Blinds nearby enemies when using an Attack Projectile Skill";
    CHECK(dps("Ice Shot", {hawk, more}) / dps("Ice Shot", {hawk}) == Approx(1.2));
    CHECK(dps("Fire Burst", {hawk, more}) / dps("Fire Burst", {hawk}) == Approx(1.0));
    const char* bracers = "Blinds Ignited enemies on hit";
    const char* ignites = "+100% Ignite chance";
    const char* base = "Adds 10 - 10 Base Ignite Damage";
    CHECK(dps("Fire Burst", {bracers, ignites, base, more}) / dps("Fire Burst", {bracers, ignites, base}) == Approx(1.2));
    CHECK(dps("Fire Burst", {bracers, more}) / dps("Fire Burst", {bracers}) == Approx(1.0));
}

TEST_CASE("Synthetic Troop and Spirit Magus damage lines written \"for\" the minions") {
    for (const auto& [line, same] : {std::pair{"+59% additional damage for Synthetic Troop Minions when having at least 40 Command",
                                               "+59% additional Synthetic Troop Minion Damage when having at least 40 Command"},
                                     {"+12% additional damage for Spirit Magi against Blinded enemies",
                                      "+12% additional Spirit Magus damage against Blinded enemies"}}) {
        const ParseResult a = parseModLine(line), b = parseModLine(same);
        INFO(line << " -> " << a.error);
        REQUIRE(a.ok);
        REQUIRE(a.mods.size() == 1);
        REQUIRE(b.mods.size() == 1);
        CHECK(a.mods[0].stat == b.mods[0].stat);
        CHECK(a.mods[0].type == ModType::Additional);
        CHECK(a.mods[0].value == Approx(b.mods[0].value));
        CHECK(a.mods[0].requiredTags == b.mods[0].requiredTags);
        CHECK(a.mods[0].requiredTags != 0);
        CHECK(a.mods[0].conditions.size() == 1);
    }
}

TEST_CASE("Dazzling Bloom's prism lines: Blind while it is in use, +12% additional damage for the Spirit Magi") {
    auto dps = [](std::initializer_list<const char*> ring, bool bloom) {
        nlohmann::json others = nlohmann::json::array();
        if (bloom) others.push_back({{"name", "Dazzling Bloom"}, {"level", 20}});
        return quickSupport("Summon Fire Magus", nullptr, 0, {}, ring, nlohmann::json::object(), others).dps;
    };
    const char* blinds = "Blinds enemies within 15 m when casting Dazzling Bloom";
    const char* more = "+12% additional damage for Spirit Magi against Blinded enemies";
    REQUIRE(dps({blinds}, true) > 0.0);
    CHECK(dps({blinds, more}, true) / dps({blinds}, true) == Approx(1.12));
    CHECK(dps({blinds, more}, false) / dps({blinds}, false) == Approx(1.0));
}

TEST_CASE("Dazzling Bloom's and Rising Edge's own bonuses for Minions (2026-12-29)") {
    auto run = [](std::initializer_list<const char*> buffs, const nlohmann::json& config = nlohmann::json::object()) {
        nlohmann::json others = nlohmann::json::array();
        for (const char* n : buffs) others.push_back({{"name", n}, {"level", 20}});
        return quickSupport("Summon Fire Magus", nullptr, 0, {}, {}, config, others).dps;
    };
    const double plain = run({});
    REQUIRE(plain > 0.0);
    // Dazzling Bloom: +31.5% for 3 s of each 5 s on an Elite, none on a normal enemy.
    CHECK(run({"Dazzling Bloom"}) / plain == Approx(1.0 + 0.315 * 0.6));
    const nlohmann::json normal = {{"flags", {"not fighting an elite"}}};
    CHECK(run({"Dazzling Bloom"}, normal) == Approx(run({}, normal)));
    // Rising Edge, up 6 s of each 10 s: alone no stacks; Dazzling Bloom, a Summon Skill, is cast 1.2 times in its 6 s, 0.6 held on average.
    CHECK(run({"Rising Edge"}) == Approx(plain));
    CHECK(run({"Rising Edge", "Dazzling Bloom"}) / run({"Dazzling Bloom"}) == Approx(1.0 + 0.05 * 0.6 * 0.6));
    CHECK(run({"Rising Edge"}, {{"vars", {{"summon skill cast", 5}}}}) / plain == Approx(1.0 + 0.25 * 0.6));
    // Two casts a second: 12 in 6 s, 5 held after 2.5 s, 3.96 on average.
    CHECK(run({"Rising Edge"}, {{"vars", {{"other summon skill casts per second", 2.0}}}}) / plain == Approx(1.0 + 0.05 * (5.0 - 25.0 / 24.0) * 0.6));
}

TEST_CASE("Supports that waited for a state nothing set: Windbolt, Empowered Insight and Element, Dual Onslaught, Reckless Aggression") {
    auto dps = [](const char* main, const char* support, const nlohmann::json& others, std::initializer_list<const char*> ring, bool twoWeapons = false, const nlohmann::json& config = nlohmann::json::object()) {
        const nlohmann::json blade = {{"slot", "Main Hand"}, {"name", "Test Blade"}, {"lines", {"178 - 178 Physical Damage", "500 Critical Strike Rating", "1.5 Attack Speed"}}};
        nlohmann::json supports = nlohmann::json::array();
        if (support) supports.push_back({{"name", support}, {"level", 20}});
        nlohmann::json active = {{{"name", main}, {"level", 20}, {"supports", supports}}};
        for (const auto& o : others) active.push_back(o);
        nlohmann::json lines = nlohmann::json::array();
        for (const char* l : ring) lines.push_back(l);
        nlohmann::json items = {blade, {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}};
        if (twoWeapons) {
            nlohmann::json off = blade;
            off["slot"] = "Off Hand";
            items.push_back(off);
        }
        nlohmann::json build = {{"name", "supports"}, {"items", items}, {"skills", {{"main", main}, {"active", active}}}};
        if (!config.empty()) build["config"] = config;
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    const nlohmann::json none = nlohmann::json::array();
    // Windbolt: +26% additional damage while having Hasten.
    CHECK(dps("Ice Shot", "Windbolt", none, {"Has Hasten"}) / dps("Ice Shot", nullptr, none, {"Has Hasten"}) == Approx(1.26));
    CHECK(dps("Ice Shot", "Windbolt", none, {}) == Approx(dps("Ice Shot", nullptr, none, {})));
    // Empowered Insight: +26% while two Empower Skills are up: Dazzling Bloom 3 s of 5, Rising Edge 6 s of 10, 0.36 of the time both.
    const nlohmann::json bloom = {{"name", "Dazzling Bloom"}, {"level", 20}}, edge = {{"name", "Rising Edge"}, {"level", 20}};
    CHECK(dps("Chain Lightning", "Empowered Insight", {bloom, edge}, {}) / dps("Chain Lightning", nullptr, {bloom, edge}, {}) == Approx(1.0 + 0.26 * 0.36));
    CHECK(dps("Chain Lightning", "Empowered Insight", nlohmann::json::array({bloom}), {}) == Approx(dps("Chain Lightning", nullptr, nlohmann::json::array({bloom}), {})));
    // Empowered Element: +24% Elemental Damage for its skill's share of the time, here 3 s of 5.
    nlohmann::json element = bloom;
    element["supports"] = {{{"name", "Empowered Element"}, {"level", 20}}};
    CHECK(dps("Chain Lightning", nullptr, nlohmann::json::array({element}), {}) / dps("Chain Lightning", nullptr, nlohmann::json::array({bloom}), {}) == Approx(1.0 + 0.24 * 0.6));
    // Dual Onslaught, Dual Wielding only: 35% on every second attack, 20% speed on the others.
    CHECK(dps("Berserking Blade", "Dual Onslaught", none, {}) == Approx(dps("Berserking Blade", nullptr, none, {})));
    const double speed = 2.0 / (1.0 + 1.0 / 1.2);
    CHECK(dps("Berserking Blade", "Dual Onslaught", none, {}, true) / dps("Berserking Blade", nullptr, none, {}, true) == Approx(1.175 * speed).epsilon(0.01));
    // Reckless Aggression: 6.2% for each of the Elite dummy's 5 enemies, with either Aggression.
    const char* attack = "Gains Attack Aggression on hit";
    CHECK(dps("Berserking Blade", "Reckless Aggression", none, {attack}) / dps("Berserking Blade", nullptr, none, {attack}) == Approx(1.31));
    const char* spell = "Has Spell Aggression";
    CHECK(dps("Chain Lightning", "Reckless Aggression", none, {spell}) / dps("Chain Lightning", nullptr, none, {spell}) == Approx(1.31));
    CHECK(dps("Berserking Blade", "Reckless Aggression", none, {}) == Approx(dps("Berserking Blade", nullptr, none, {})));
}

// The owner's rulings of 2026-12-23.
TEST_CASE("Still Charge: only the first use after stopping, so none by default; Config \"still charge\" counts every use") {
    // Its other card lines have no effect on damage, so the switch is the whole difference.
    auto run = [](const nlohmann::json& config) { return quickSupport("Leap Attack", "Still Charge", 0, {}, {}, config).dps; };
    const double off = run({{"flags", nlohmann::json::array()}}), on = run({{"flags", nlohmann::json::array({"still charge"})}});
    REQUIRE(off > 0.0);
    CHECK(quickSupport("Leap Attack", nullptr, 0, {}).dps == Approx(off));
    const double bonus = on / off - 1.0;
    CHECK(bonus >= 0.225);
    CHECK(bonus <= 0.40);
}

TEST_CASE("A Cane's chance to trigger the Main Spell Skill once more: plain casts, no Spell Burst of their own") {
    const char* line = "+8% chance to trigger the Main Spell Skill 1 additional time when using it";
    auto run = [](const char* skill, std::initializer_list<const char*> ring) { return quickSupport(skill, nullptr, 0, {}, ring); };
    const SkillDpsResult plain = run("Chain Lightning", {}), more = run("Chain Lightning", {line});
    CHECK(more.dps / plain.dps == Approx(1.08));
    const char* burst = "+4 Max Spell Burst";
    const SkillDpsResult b = run("Chain Lightning", {burst}), bMore = run("Chain Lightning", {burst, line});
    CHECK(bMore.spellBurstsPerSecond == Approx(b.spellBurstsPerSecond));
    CHECK(bMore.actionsPerSecond - b.actionsPerSecond == Approx(0.08 * b.castsPerSecond));
    CHECK(run("Ice Shot", {line}).dps == Approx(run("Ice Shot", {}).dps));   // an Attack
}

TEST_CASE("Great Library counts each installed Kismet once; Hanging Bird's Lucky Damage needs 3 stacks of Deflection") {
    const char* line = "Additionally increases damage by 2% (stacks) for every unique Kismet installed";
    auto run = [&](std::vector<const char*> names, bool with, const nlohmann::json& config = nlohmann::json::object(), const char* extra = nullptr) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Fire Burst";
        build["skills"]["active"] = {{{"name", "Fire Burst"}, {"supports", nlohmann::json::array()}}};
        nlohmann::json fates = nlohmann::json::object();
        for (std::size_t i = 0; i < names.size(); ++i) fates[std::to_string(i)] = {{"name", names[i]}, {"values", nlohmann::json::array()}};
        nlohmann::json lines = nlohmann::json::array();
        if (with) lines.push_back(line);
        if (extra) lines.push_back(extra);
        build["pactspirits"] = {{{"kind", "pact"}, {"name", "Test"}, {"fates", fates}, {"lines", lines}}};
        if (!config.empty()) build["config"] = config;
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    const std::vector<const char*> page = {"Dual Kismet: Great Library", "Dual Kismet: Great Library", "Kismet: Hawk", "Kismet: Creek",
                                           "Micro Fate: Fire Resistance"};
    CHECK(run(page, true) / run(page, false) == Approx(1.06));   // three names, added up
    const char* lucky = "When having at least 3 stacks of Deflection, Damage gains Lucky";
    CHECK(run({}, false, nlohmann::json::object(), lucky) == Approx(run({}, false)));
    const double always = run({}, false, nlohmann::json::object(), "Lucky Damage");
    auto stacks = [](double n) { return nlohmann::json{{"vars", {{"stack of deflection", n}}}}; };
    CHECK(run({}, false, stacks(2), lucky) == Approx(run({}, false)));
    CHECK(run({}, false, stacks(3), lucky) == Approx(always));
    CHECK(run({}, false, stacks(4), lucky) == Approx(always));
    // The switch it had before (2026-12-23 to 12-30), in a saved build: 3 stacks, unless the build sets a count.
    nlohmann::json old = {{"flags", nlohmann::json::array({"at least 3 stacks of deflection"})}};
    CHECK(run({}, false, old, lucky) == Approx(always));
    old["vars"] = {{"stack of deflection", 0}};
    CHECK(run({}, false, old, lucky) == Approx(run({}, false)));
}

TEST_CASE("Hanging Bird: a pair on the Pact page gives Lucky Damage at 3 stacks of Deflection") {
    auto run = [&](int copies, bool deflection, bool inUndetermined = false) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Fire Burst";
        build["skills"]["active"] = {{{"name", "Fire Burst"}, {"supports", nlohmann::json::array()}}};
        const nlohmann::json bird = {{"name", "Dual Kismet: Hanging Bird"}, {"values", nlohmann::json::array()}};
        const nlohmann::json plain = {{"name", "Dual Kismet: Bird in a Pond"}, {"values", nlohmann::json::array()}};   // one copy: nothing
        nlohmann::json pact = {{"kind", "pact"}, {"name", "Dreamweaver"}, {"level", 6}};
        pact["fates"] = {{"6", plain}, {"7", plain}};
        pact["undetermined"] = {{"variant", "2 Medium + 1 Micro"}, {"slots", {nullptr, nullptr, nullptr}}};
        for (int i = 0; i < copies; ++i)
            if (inUndetermined) pact["undetermined"]["slots"][static_cast<std::size_t>(i)] = bird;
            else pact["fates"][std::to_string(6 + i)] = bird;
        build["pactspirits"] = nlohmann::json::array({pact});
        if (deflection) build["config"]["vars"]["stack of deflection"] = 3;
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    const double none = run(0, true);
    CHECK(run(2, true) > none * 1.01);
    CHECK(run(2, false) == Approx(none));
    CHECK(run(1, true) == Approx(none));
    // In an Undetermined Fate's Medium slots too (2 Medium + 1 Micro: a player's report, 2026-12-30).
    CHECK(run(2, true, true) == Approx(run(2, true)));
}

TEST_CASE("Circle of Life: your Growth is 80% of the Spirit Magus', +1% additional Magus damage a whole 10") {
    const char* share = "Gains Growth equal to 80% of the nearest Spirit Magus every 1s, and Growth gains Return Speed equal to Command";
    const char* line = "For every 10 Growth, +1% additional damage for Spirit Magi, 0.1% additional Physique and 0.5% Skill Area for yourself";
    auto ratio = [&](double growth) {
        const nlohmann::json config = {{"vars", {{"spirit magus growth", growth}}}};
        return quickSupport("Summon Fire Magus", nullptr, 0, {}, {share, line}, config).dps /
               quickSupport("Summon Fire Magus", nullptr, 0, {}, {share}, config).dps;
    };
    CHECK(ratio(100.0) == Approx(1.08));
    CHECK(ratio(310.0) == Approx(1.24));   // 248: 24 whole steps
}

// The second coverage pass of 2026-12-23.
TEST_CASE("Kismet: Ice Soul's Frostbite, and Max Frostbite Rating from a Module or a follower") {
    const char* soul = "Inflicts Frostbite on nearby enemies";
    CHECK(quickSupport("Corrosion Focus", nullptr, 0, {}).frostbiteRating == Approx(0.0));
    const double base = quickSupport("Corrosion Focus", nullptr, 0, {}, {soul}).frostbiteRating;
    REQUIRE(base > 0.0);
    const char* wide = "Frostbite Rating can exceed its upper limit, up to 200";
    CHECK(quickSupport("Corrosion Focus", nullptr, 0, {}, {soul, wide, "Minions summoned by this skill grant +30 Max Frostbite Rating to the summoner"}).frostbiteRating ==
          Approx(base + 30.0));
    CHECK(quickSupport("Corrosion Focus", nullptr, 0, {}, {soul, wide, "Piercing Cold : +20 Max Frostbite Rating for this unit and allies for 4s when this skill hits an enemy"})
              .frostbiteRating == Approx(base + 20.0));
}

TEST_CASE("Prism Butterfly Distillate: every Infiltration for Spells while its Elixir is up") {
    const nlohmann::json elixir = nlohmann::json::array({{{"name", "Prism Butterfly Distillate"}, {"level", 20}}});
    const char* charge = "Elixir Skills gain 15 Charging Progress every second";
    const char* res = "+100% Elemental Resistance Penetration";   // hides nothing: both runs have it
    const SkillDpsResult without = quickSupport("Fire Burst", nullptr, 0, {}, {charge, res});
    const SkillDpsResult with = quickSupport("Fire Burst", nullptr, 0, {}, {charge, res}, nlohmann::json::object(), elixir);
    INFO(with.dps / without.dps);
    CHECK(breakdownHas(with, "Buffs", "Prism Butterfly Distillate"));
    auto row = [](const SkillDpsResult& r, const char* name) {
        return std::ranges::any_of(r.coldRamps, [&](const ColdRamp& c) { return c.label == name; });
    };
    for (const char* name : {"Fire Infiltration", "Cold Infiltration", "Lightning Infiltration"}) {
        CHECK(row(with, name));
        CHECK_FALSE(row(without, name));
    }
}

TEST_CASE("Radical Evolution Theory: 40% of the final Origin of Spirit Magus Effect bonus is that aura's Aura Effect") {
    const char* line = "[Radical Evolution Theory: Spell Amplification] 40% of the final bonus applied to Origin of Spirit Magus Effect is also applied to Spell Amplification's Aura Effect bonus";
    auto dps = [](std::initializer_list<const char*> ring) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Path of Flames";
        build["skills"]["active"] = {{{"name", "Path of Flames"}}};
        build["skills"]["passive"] = {{{"name", "Spell Amplification"}, {"level", 20}}};
        nlohmann::json lines = nlohmann::json::array();
        for (const char* l : ring) lines.push_back(l);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    const char* origin = "+50% Origin of Spirit Magus Effect";
    const char* more = "+20% additional Origin of Spirit Magus Effect";
    REQUIRE(dps({"+32% Spell Amplification Aura Effect"}) > dps({}));
    CHECK(dps({line, origin, more}) == Approx(dps({"+32% Spell Amplification Aura Effect"})));   // 1.5 x 1.2 = +80%, 40% of it
    CHECK(dps({line}) == Approx(dps({})));
}

TEST_CASE("Mind Control: Befuddle needs 3 Crowd Control effects; Corrosion Focus: Clustering needs you within 6 m") {
    const char* fuddle = "+40% additional damage when the target of the supported skill are affected by 3 or more crowd control effects";
    const char* none = "+0% additional damage for the supported skill";
    auto befuddle = [&](double types) {
        return canvasRun("Mind Control", "Mind Control: Befuddle (Magnificent)", {fuddle}, {{"crowd control types", types}}).dps /
               canvasRun("Mind Control", "Mind Control: Befuddle (Magnificent)", {none}, {{"crowd control types", types}}).dps;
    };
    CHECK(befuddle(2.0) == Approx(1.0));
    CHECK(befuddle(3.0) == Approx(1.4));
    const char* near = "If the character is within 6 m of a Projectile launched by the supported skill, +50% additional damage for the Projectile";
    const char* sup = "Corrosion Focus: Clustering (Magnificent)";
    auto ratio = [&](const nlohmann::json& config) {
        return quickSupport("Corrosion Focus", sup, 2, {near}, {}, config).dps / quickSupport("Corrosion Focus", sup, 2, {none}, {}, config).dps;
    };
    CHECK(ratio(nlohmann::json::object()) == Approx(1.5));
    CHECK(ratio({{"flags", nlohmann::json::array({"not nearby the enemy"})}}) == Approx(1.0));
}

TEST_CASE("Blazing Bullet: Dual Resonance: a 60% chance of a second explosion of the same damage") {
    const char* sup = "Blazing Bullet: Dual Resonance (Noble)";
    const char* line = "When an explosion of the supported skill hits, there is a 60% chance to generate a smaller secondary explosion at the enemy's "
                       "location, which deals the same damage as the original explosion";
    const SkillDpsResult with = quickSupport("Blazing Bullet", sup, 4, {line}), without = quickSupport("Blazing Bullet", sup, 4, {"+0% additional damage for the supported skill"});
    CHECK(componentDps(with, "blazing explosion") / componentDps(without, "blazing explosion") == Approx(1.6));
    CHECK(with.hitDps / without.hitDps == Approx(2.6 / 2.0));
}

TEST_CASE("Howling Gale: Furious Sweep's frequency a channeled stack, Eye of the Gale's speed") {
    const char* none = "+0% additional damage for the supported skill";
    const char* sweep = "Howling Gale: Furious Sweep (Noble)";
    const char* line = "+8% additional Attack Frequency for this skill's Gale for each channeled stack instead of increasing the Skill Area of this skill's Gale";
    CHECK(quickSupport("Howling Gale", sweep, 4, {line}).dps / quickSupport("Howling Gale", sweep, 4, {none}).dps == Approx(1.4));   // 5 stacks
    const char* eye = "Howling Gale: Eye of the Gale (Noble)";
    const char* follows = "The supported skill's Gale follows the character instead of tracking enemies. +25% additional Attack and Cast Speed and "
                          "+20% Projectile Speed when your character is within this skill's Gale";
    CHECK(quickSupport("Howling Gale", eye, 4, {follows}).dps / quickSupport("Howling Gale", eye, 4, {none}).dps == Approx(1.25));
}

TEST_CASE("Howling Gale: Rapid Sweep at its 10 stacks; Haunting Abomination: Misdeeds averages the Terra's expansion") {
    const char* none = "+0% additional damage for the supported skill";
    const char* sweep = "Howling Gale: Rapid Sweep (Magnificent)";
    const char* grows = "+4% additional damage for every 1s the Gale of the skill lasts. Stacks up to 10 time(s). For every channeled stack this skill "
                        "loses, loses 2 stacks of this buff. All stacks of this buff are lost when all channeled stacks are lost";
    const double still = quickSupport("Howling Gale", sweep, 2, {none}).dps;
    CHECK(quickSupport("Howling Gale", sweep, 2, {grows}).dps / still == Approx(1.4));
    CHECK(quickSupport("Howling Gale", sweep, 2, {grows}, {}, {{"vars", {{"gale seconds", 3.0}}}}).dps / still == Approx(1.12));
    const char* misdeeds = "Haunting Abomination: Misdeeds (Noble)";
    const char* expands = "Additionally increases this skill's damage when the supported skill's Terra expands: +14% additional damage for every 1s the "
                          "expansion lasts";
    // A 6 s Terra: 0, 1, ... 5 whole seconds, 2.5 on average.
    CHECK(quickSupport("Haunting Abomination", misdeeds, 4, {expands}).dps / quickSupport("Haunting Abomination", misdeeds, 4, {none}).dps == Approx(1.35));
    // Recast every 3 s: 0, 1, 2 seconds.
    const nlohmann::json quick = {{"vars", {{"terra recast interval", 3.0}}}};
    CHECK(quickSupport("Haunting Abomination", misdeeds, 4, {expands}, {}, quick).dps /
              quickSupport("Haunting Abomination", misdeeds, 4, {none}, {}, quick).dps == Approx(1.14));
}

TEST_CASE("Split Firebolt: Focal Point counts the small fireballs, Split adds 2") {
    const char* none = "+0% additional damage for the supported skill";
    const char* focal = "+10% additional Hit Damage for large fireballs for every 1 forked small fireball(s) the supported skill has";
    const char* split = "+2 to the Quantity of forked small fireballs for the supported skill";
    const double plain = quickSupport("Split Firebolt", "Split Firebolt: Focal Point (Noble)", 4, {none}).dps;
    CHECK(quickSupport("Split Firebolt", "Split Firebolt: Focal Point (Noble)", 4, {focal}).dps / plain == Approx(1.3));
    CHECK(quickSupport("Split Firebolt", "Split Firebolt: Focal Point (Noble)", 4, {focal, split}).dps / plain == Approx(1.5));
}

TEST_CASE("Fire Burst: Converge explodes the casts Violent Blast triggers 2 more times") {
    const char* rating = "+1000 Critical Strike Rating";
    const char* blast = "When the supported skill lands a Critical Strike, triggers the supported skill on the target once";
    const char* converge = "When the supported skill is triggered by its own Critical Strike, explodes 2 additional time(s)";
    const char* sup = "Fire Burst: Converge (Noble)";
    const SkillDpsResult own = quickSupport("Fire Burst", sup, 4, {"+0% additional damage for the supported skill"}, {rating});
    REQUIRE(own.critChance > 0.0);
    CHECK(quickSupport("Fire Burst", sup, 4, {blast, converge}, {rating}).dps / own.dps == Approx(1.0 + 3.0 * own.critChance));
    CHECK(quickSupport("Fire Burst", sup, 4, {converge}, {rating}).dps == Approx(own.dps));   // nothing triggers it
}

TEST_CASE("Corrosion Focus: Splash: an orb for every +2 Projectile Quantity, 2 at most, at its 55% falloff") {
    const char* sup = "Corrosion Focus: Splash (Noble)";
    const char* orbs = "For every +2 to Projectile Quantity, the supported skill launches 1 additional Projectile(s), up to 2 additional Projectile(s)";
    const char* falloff = "Corrosion Orb's Shotgun Effect falloff coefficient is 55%";
    auto hits = [&](const char* quantity) { return quickSupport("Corrosion Focus", sup, 4, {orbs, falloff}, {quantity}).hitsPerCast; };
    CHECK(hits("+1 Projectile Quantity") == Approx(1.0));
    CHECK(hits("+3 Projectile Quantity") == Approx(1.45));
    CHECK(hits("+9 Projectile Quantity") == Approx(1.9));
}

TEST_CASE("Ice Focus: Shattered Ice's cost, Permafrost's quicker Spikes, Frigid Wind's stacks") {
    auto run = [](std::vector<std::string> lines, std::vector<std::string> ring = {}) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Fire Burst";
        build["skills"]["active"] = nlohmann::json::array({{{"name", "Fire Burst"}, {"supports", nlohmann::json::array()}}});
        const nlohmann::json sup = {{"name", "Ice Focus: Permafrost (Magnificent)"}, {"stars", 1}, {"lines", lines}};
        build["skills"]["passive"] = nlohmann::json::array({{{"name", "Ice Focus"}, {"level", 20}, {"supports", nlohmann::json::array({nullptr, nullptr, sup})}}});
        ring.push_back("+400% Cast Speed");
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", ring}});
        build["config"]["flags"] = nlohmann::json::array({"frostbitten"});
        const BuildState b = loadBuild(gameData(), build);
        for (const LineReport& l : b.lines)
            if (l.source.find("Permafrost") != std::string::npos) {
                INFO(l.line << " -> " << l.error);
                CHECK(l.ok);
            }
        return calculateMainSkillDps(b).focusDps;
    };
    const std::string none = "+0% additional damage for the supported skill", fast = "+300% Focus Speed";
    const double plain = run({none});   // 30 Pts every 0.4 s, 45 a Spike
    REQUIRE(plain > 0.0);
    CHECK(run({"+100% additional Focus Pts consumed for the supported skill"}) / plain == Approx(0.5));
    // +200% Focus Pts: 5 Spikes' worth a second, 2 a second without Permafrost, 5 with its +150% at most.
    const std::string frost = "The bonus and additional bonus to Cast Speed are also applied to the Interval of Glacial Spikes generated by the supported skill, up to 150%";
    CHECK(run({none}, {fast}) / plain == Approx(2.0 / (75.0 / 45.0)));
    CHECK(run({frost}, {fast}) / run({none}, {fast}) == Approx(2.5));
    // Frigid Wind: 75 Pts gained, 90 spent a second: the storm lasts 6.67 s, (0+1+2+3+4+5 + 5 x 0.67) / 6.67 stacks. With more gained it never ends.
    const std::string wind = "+25% additional Skill Area and +5% additional damage every second for the supported skill while the Ice Storm lasts. Stacks up to 5 time(s)";
    CHECK(run({wind}) / plain == Approx(1.0 + 0.05 * (15.0 + 5.0 * (20.0 / 3.0 - 6.0)) / (20.0 / 3.0)).epsilon(0.002));
    CHECK(run({wind}, {fast}) / run({none}, {fast}) == Approx(1.25));
}

TEST_CASE("Scorching Pulse pulses again with a Flame Core; Thornfield: Sacrifice at its 10 stacks") {
    const nlohmann::json core = nlohmann::json::array({{{"name", "Flame Core"}, {"level", 20}}});
    const nlohmann::json off = {{"flags_off", nlohmann::json::array({"flame core nearby"})}};
    const double once = quickSupport("Scorching Pulse", nullptr, 0, {}).hitDps;
    CHECK(quickSupport("Scorching Pulse", nullptr, 0, {}, {}, nlohmann::json::object(), core).hitDps / once == Approx(2.0));
    CHECK(quickSupport("Scorching Pulse", nullptr, 0, {}, {}, off, core).hitDps / once == Approx(1.0));
    const char* sup = "Thornfield: Sacrifice (Magnificent)";
    auto sacrifice = [&](const nlohmann::json& config) {   // its card's own lines
        return quickSupport("Thornfield", sup, 2, {"+0% additional damage for the supported skill"}, {}, config).dps;
    };
    CHECK(sacrifice(nlohmann::json::object()) / sacrifice({{"vars", {{"skill buff stacks", 0.0}}}}) == Approx(std::pow(1.02, 10.0)));
}

TEST_CASE("Valkyrie's Hymn: 4 stacks and the Pactspirit's, for the Elemental Damage of attacks (tlidb hover)") {
    const char* gain = "Gains 1 stack of Valkyrie's Hymn for every 2% Max Mana consumed";
    const char* cold = "Converts 100% of Physical Damage to Cold Damage";
    auto dps = [&](const char* skill, std::initializer_list<const char*> ring, const nlohmann::json& config = nlohmann::json::object()) {
        return quickSupport(skill, nullptr, 0, {}, ring, config).dps;
    };
    const double plain = dps("Moon Strike", {cold});
    CHECK(dps("Moon Strike", {cold, gain}) / plain == Approx(std::pow(1.04, 4.0)));
    CHECK(dps("Moon Strike", {cold, gain, "+2 Max Valkyrie's Hymn Stacks"}) / plain == Approx(std::pow(1.04, 6.0)));
    CHECK(dps("Moon Strike", {cold, gain}, {{"vars", {{"valkyrie's hymn stacks", 1.0}}}}) / plain == Approx(1.04));
    CHECK(dps("Moon Strike", {gain}) == Approx(dps("Moon Strike", {})));   // Physical
    CHECK(dps("Fire Burst", {gain}) == Approx(dps("Fire Burst", {})));     // not an attack
    CHECK(dps("Fire Burst", {gain, "+8% Elemental Damage for every stack of Valkyrie's Hymn"}) / dps("Fire Burst", {}) == Approx(1.32));
}

TEST_CASE("Valkyrie's Hymn needs Mana to be consumed (issue 86)") {
    // The DPS against the same build with the stacks set to none: 1.04^4, and the max-stack Penetration.
    auto hymn = [](bool sealed, bool triggered, bool another) {
        auto dps = [&](const nlohmann::json& vars) {
            nlohmann::json build = attackBuild(false, false);
            build["skills"]["main"] = "Moon Strike";
            nlohmann::json strike = {{"name", "Moon Strike"}};
            if (triggered) strike["supports"] = nlohmann::json::array({nlohmann::json{{"name", "Activation Medium: Rhythm"}, {"values", {26, 0.3}}}});
            build["skills"]["active"] = nlohmann::json::array({strike});
            if (another) build["skills"]["active"].push_back({{"name", "Fire Burst"}});
            if (sealed)
                for (const char* aura : {"Precise: Weapon Amplification", "Precise: Frigid Domain"})
                    build["skills"]["passive"].push_back({{"name", aura}, {"enabled", true}});
            build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                                      {"lines", {"Converts 100% of Physical Damage to Cold Damage", "Gains 1 stack of Valkyrie's Hymn for every 2% Max Mana consumed",
                                                 "Upon reaching Max Valkyrie's Hymn Stacks, +10% Elemental Resistance Penetration"}}});
            build["config"]["vars"] = vars;
            return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
        };
        const double none = dps({{"valkyrie's hymn stacks", 0.0}});
        REQUIRE(none > 0.0);
        // One stack short of the max holds the stacks' damage without the Penetration.
        CHECK(dps({{"valkyrie's hymn stacks", 3.0}}) / none == Approx(std::pow(1.04, 3.0)));
        return dps(nlohmann::json::object()) / none;
    };
    const double full = hymn(false, false, false);
    CHECK(full > std::pow(1.04, 4.0) * 1.05);
    CHECK(hymn(true, false, false) == Approx(1.0));   // two auras seal all Mana: none to consume
    CHECK(hymn(true, false, true) == Approx(1.0));
    CHECK(hymn(false, true, false) == Approx(1.0));   // a triggered cast is free
    CHECK(hymn(false, true, true) == Approx(full));   // the other skill's casts fill it
}

TEST_CASE("Hail Mary: a Batter and one more a Terra Charge each cast, cast as the charges fill (owner, 2026-12-23)") {
    const char* sup = "Haunting Abomination: Hail Mary (Noble)";
    const char* line = "The supported skill no longer deals damage once at intervals. Instead, it launches 1 additional high-damage Batter for every stack "
                       "of Terra Charge consumed when cast. Batter deals +50% additional Hit Damage. Batter Interval: 0.3s";
    const SkillDpsResult one = quickSupport("Haunting Abomination", sup, 4, {line});
    CHECK(one.hitsPerCast == Approx(2.0));
    CHECK(one.castsPerSecond == Approx(1.0));   // the cast itself takes 1 s, the charge 0.5 s
    const SkillDpsResult five = quickSupport("Haunting Abomination", sup, 4, {line}, {"Max Terra Charge Stacks +4"});
    CHECK(five.hitsPerCast == Approx(6.0));
    CHECK(five.castsPerSecond == Approx(1.0 / 2.5));   // 5 charges at 0.5 s
    CHECK(five.averageHit / one.averageHit == Approx((1.0 + 0.26 * 5.0) / 1.26));
    const SkillDpsResult terra = quickSupport("Haunting Abomination", nullptr, 0, {});
    CHECK(one.averageHit / terra.averageHit == Approx(1.5));
}

TEST_CASE("Moon Strike: Lunar Ring repeats a Steep Strike at its chance, more with Max Mana (owner, 2026-12-23)") {
    const char* sup = "Moon Strike: Lunar Ring (Magnificent)";
    const char* line = "When the supported skill casts a Steep Strike, there is a 36% chance to launch a circular attack. For every 150 Max Mana, +1% to the trigger "
                       "chance of this effect, up to +36%";
    auto steep = [&](const char* text, double mana) {
        return componentDps(quickSupport("Moon Strike", sup, 2, {text}, {}, {{"vars", {{"max mana", mana}}}}), "steep strike");
    };
    const char* none = "+0% additional damage for the supported skill";
    CHECK(steep(line, 0.0) / steep(none, 0.0) == Approx(1.36));
    CHECK(steep(line, 1500.0) / steep(none, 1500.0) == Approx(1.46));
    CHECK(steep(line, 60000.0) / steep(none, 60000.0) == Approx(1.72));
}

TEST_CASE("The Rat Guard's Spell Damage counts half the time (owner, 2026-12-23)") {
    const char* guard = "+25% additional Spell Damage for allies within a certain area of the Rat Guard";
    CHECK(quickSupport("Fire Burst", nullptr, 0, {}, {guard}).dps / quickSupport("Fire Burst", nullptr, 0, {}).dps == Approx(1.125));
    CHECK(quickSupport("Berserking Blade", nullptr, 0, {}, {guard}).dps == Approx(quickSupport("Berserking Blade", nullptr, 0, {}).dps));
}

TEST_CASE("Moon Strike takes Spell Damage bonuses, itself alone and once with Unsullied Blade's line (tlidb)") {
    auto dps = [](const char* skill, std::initializer_list<const char*> gear) { return quickSupport(skill, nullptr, 0, {}, gear).dps; };
    const char* blade = "Bonus and additional bonus to Spell Damage and also apply to Attack Damage";
    const double plain = dps("Moon Strike", {});
    REQUIRE(plain > 0.0);
    CHECK(dps("Moon Strike", {"+50% additional Spell Damage"}) / plain == Approx(1.5));
    CHECK(dps("Moon Strike", {"+50% additional Spell Damage", blade}) / plain == Approx(1.5));
    CHECK(dps("Moon Strike", {"+100% Spell Damage"}) == Approx(dps("Moon Strike", {"+100% Attack Damage"})));
    CHECK(dps("Berserking Blade", {"+50% additional Spell Damage"}) == Approx(dps("Berserking Blade", {})));
}

TEST_CASE("Speed Phantom's Remnant and Black Hole deal their own damage, once a cooldown") {
    const SkillDpsResult phantom = quickSupport("Speed Phantom", nullptr, 0, {});
    REQUIRE(phantom.dps > 0.0);
    CHECK(phantom.castsPerSecond == Approx(1.0 / 3.0));   // 3 s
    CHECK(quickSupport("Speed Phantom", nullptr, 0, {}, {"+100% Cooldown Recovery Speed"}).dps / phantom.dps == Approx(2.0));
    CHECK(quickSupport("Speed Phantom", nullptr, 0, {}, {}, {{"vars", {{"remnant stacks", 2.0}}}}).dps / phantom.dps == Approx(2.0));

    // Black Hole: 249 a second for 4 s of every 10, its Euphoria (+35%) and its 100 Affliction up while it is.
    const SkillDpsResult hole = quickSupport("Black Hole", nullptr, 0, {});
    REQUIRE(hole.dps > 0.0);
    CHECK(quickSupport("Black Hole", nullptr, 0, {}, {"+50% Skill Effect Duration"}).dps / hole.dps == Approx(1.5));
    CHECK(quickSupport("Black Hole", nullptr, 0, {}, {"+400% Cooldown Recovery Speed"}).dps / hole.dps == Approx(2.5));   // never more than one
    CHECK(quickSupport("Black Hole", nullptr, 0, {}, {"100 Affliction inflicted per second"}).dps == Approx(hole.dps));
}

TEST_CASE("Leap Attack on the spot is 2.67 times as fast as far leaps (owner's clip, 2026-12-26)") {
    const SkillDpsResult near = quickSupport("Leap Attack", nullptr, 0, {}), far = quickSupport("Leap Attack", nullptr, 0, {}, {}, {{"flags", {"long leaps"}}});
    REQUIRE(far.castsPerSecond > 0.0);
    CHECK(near.castsPerSecond / far.castsPerSecond == Approx(2.67));
}

TEST_CASE("Spiral Strike: hits a dash and its own Attack Speed falloff (owner's clips, 2026-12-30)") {
    // The owner's two swords (1.67 and 1.68 /s); the sheet's Attack Speed and the hits counted on the dummy.
    auto dash = [](double increased, double additional) {
        nlohmann::json build = attackBuild(true, false);
        for (auto& item : build["items"])
            if (item["slot"] == "Main Hand" || item["slot"] == "Off Hand")
                item["lines"] = {"57 - 57 Physical Damage", "500 Critical Strike Rating",
                                 item["slot"] == "Main Hand" ? "1.67 Attack Speed" : "1.68 Attack Speed"};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                                  {"lines", {std::format("+{:g}% Attack Speed", increased), std::format("+{:g}% additional Attack Speed", additional)}}});
        build["skills"]["main"] = "Spiral Strike";
        build["skills"]["active"] = {{{"name", "Spiral Strike"}, {"level", 20}}};
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    const double dual = 1.1;   // two weapons: 10% additional Attack Speed, in the sheet's figure
    struct Seen { double increased, additional, sheet, hits; };
    for (const Seen& seen : {Seen{0, 10, 1.805, 2}, Seen{72, 10, 2.39, 3}, Seen{126, 10, 2.67, 4}, Seen{169, 43, 3.52, 4},
                             Seen{212, 61, 4.05, 4}, Seen{265, 43, 3.86, 4}, Seen{265, 52, 4.05, 4}}) {
        INFO(seen.increased << " / " << seen.additional);
        const SkillDpsResult r = dash(seen.increased, ((1.0 + seen.additional / 100.0) / dual - 1.0) * 100.0);
        // The sheet shows the rate; held down, a dash takes at least 8 game frames (clip 2026-12-30_1912: 3.75 a second at 3.84 to 4.59).
        CHECK(r.castsPerSecond == Approx(std::min(seen.sheet, 3.75)).epsilon(0.012));
        const SheetStat* row = sheetRow(r, "Attacks per second");
        REQUIRE(row);
        CHECK(std::stod(row->value) == Approx(seen.sheet).epsilon(0.012));
        CHECK(r.hitsPerCast == Approx(seen.hits));
    }
}

TEST_CASE("Thunderlight Bond's Euphoria makes damage Lucky") {
    CHECK(parseModLine("Damage triggers Lucky when buffs are persistent").mods.at(0).stat == "LuckyDamage");
}

TEST_CASE("The Nether King's Scorching Pulse Reaps when a Reap rolls it, no sooner than its cooldown") {
    const char* reap = "Reaps 0.2 s of Damage Over Time when dealing Damage Over Time. The effect has a 1 s Recovery Time against the same target";
    const char* pulse = "20% chance to trigger Lv. 1 Scorching Pulse when Reaping. Interval: 2 s";
    const double one = quickSupport("Wilting Beam", nullptr, 0, {}, {reap}).reapingDps;
    REQUIRE(one > 0.0);
    CHECK(quickSupport("Path of Flames", nullptr, 0, {}, {pulse}).reapingDps == 0.0);   // no Reap of yours to roll it
    const SkillDpsResult plain = quickSupport("Path of Flames", nullptr, 0, {}, {reap}), with = quickSupport("Path of Flames", nullptr, 0, {}, {reap, pulse});
    // One Reap a second of 0.2 s; the pulse's 1.25 s once every 5 s (cooldown) + 5 s (1 / 20% of one a second).
    CHECK(with.reapingDps / plain.reapingDps == Approx(1.0 + 1.25 / 10.0 / 0.2));
    // Shared builds hold the line with a space before the period.
    const char* spaced = "20% chance to trigger Lv. 1 Scorching Pulse when Reaping . Interval: 2 s";
    CHECK(quickSupport("Path of Flames", nullptr, 0, {}, {reap, spaced}).reapingDps == Approx(with.reapingDps));
}

TEST_CASE("Shockwave Warcry: Combo Finishers gain its bonus for each enemy the Warcry affects") {
    const ParseResult p = parseModLine("5.95% additional damage and Ailment Damage for Combo Finishers for each enemy affected, stacking up to 8 time(s)");
    REQUIRE(p.ok);
    REQUIRE(p.mods.size() == 1);
    CHECK(p.mods[0].type == ModType::Additional);
    CHECK(p.mods[0].value == Approx(5.95));
    REQUIRE(p.mods[0].per);
    CHECK(p.mods[0].per->var == "enemies affected by warcry");
    CHECK(p.mods[0].per->maxSteps == 8.0);
    const nlohmann::json warcry = nlohmann::json::array({{{"name", "Shockwave Warcry"}, {"level", 20}}});
    CHECK(quickSupport("Crescent Slash", nullptr, 0, {}, {}, nlohmann::json::object(), warcry).dps > quickSupport("Crescent Slash", nullptr, 0, {}).dps);
}

TEST_CASE("Crossing the Divine Threshold: +1 max of every Blessing outside the Divine Realm") {
    const ParseResult p = parseModLine("+1 to max stacks of all Blessings while outside the Divine Realm");
    REQUIRE(p.ok);
    REQUIRE(p.mods.size() == 3);
    for (const Mod& m : p.mods) CHECK(m.conditions.at(0).flag == "outside divine realm");
}

// The owner's rulings of 2026-12-23.
TEST_CASE("Leap Attack's buff on a Demolisher Charge: 5 bonuses on an Elite, the consuming leap has them (owner, 2026-12-23)") {
    const char* inc = "+100% damage";
    auto leap = [&](double enemies) { return quickSupport("Leap Attack", nullptr, 0, {}, {inc}, {{"vars", {{"enemy count", enemies}}}}); };
    CHECK(quickSupport("Leap Attack", nullptr, 0, {}, {inc}).dps == Approx(leap(5.0).dps));
    // Increased damage: each bonus adds the same share of +20% on top of 1 + 100%.
    const double none = leap(0.0).dps, one = leap(1.0).dps, five = leap(5.0).dps;
    CHECK((five - none) / (one - none) == Approx(5.0));
    CHECK(one / none > 1.03);
    CHECK(one / none < 1.1 + 1e-9);
    CHECK(breakdownHas(leap(5.0), "Buffs", "Leap Attack's buff: 5 bonuses (+100% damage)"));
}

TEST_CASE("Royal Arsenal counts the Magnificent and Noble supports equipped (owner, 2026-12-23)") {
    const char* magnificent = "[Royal Arsenal] For every activated Magnificent Support Skill, +50% Projectile Speed, up to 150%";
    const char* noble = "For every activated Noble Support Skill, +10% additional Projectile Damage, up to 30%";
    for (const char* l : {magnificent, noble}) CHECK(parseModLine(l).ok);
    auto dps = [&](int nobles, bool line) {
        nlohmann::json others = nlohmann::json::array();
        for (int i = 0; i < nobles; ++i)
            others.push_back({{"name", i == 0 ? "Mind Control" : i == 1 ? "Ring of Ice" : i == 2 ? "Howling Gale" : "Moon Strike"},
                              {"supports", nlohmann::json::array({{{"name", "Test Support (Noble)"}, {"lines", nlohmann::json::array()}}})}});
        return line ? quickSupport("Ice Shot", nullptr, 0, {}, {noble}, nlohmann::json::object(), others).dps
                    : quickSupport("Ice Shot", nullptr, 0, {}, {}, nlohmann::json::object(), others).dps;
    };
    CHECK(dps(0, true) == Approx(dps(0, false)));
    CHECK(dps(2, true) / dps(2, false) == Approx(1.2));
    CHECK(dps(4, true) / dps(4, false) == Approx(1.3));
}

TEST_CASE("Centralized Loading: +2 projectiles on a rolled share of casts, never a part of one (owner, 2026-12-23)") {
    const nlohmann::json loading = nlohmann::json::array({{{"name", "Centralized Loading"}, {"level", 20}}});
    auto run = [&](const nlohmann::json& vars, const nlohmann::json& others) {
        return quickSupport("Corrosive Throw", nullptr, 0, {}, {"Has Shotgun Effect"}, {{"vars", vars}}, others);
    };
    const SkillDpsResult with = run({{"centralized loading projectiles", 1}, {"centralized loading uptime", 1}}, loading);
    const SkillDpsResult without = run({{"centralized loading projectiles", 0}, {"centralized loading uptime", 1}}, loading);
    const SkillDpsResult both = run({{"centralized loading uptime", 1}}, loading);
    REQUIRE(with.dps > without.dps);
    CHECK(both.dps == Approx(0.7 * without.dps + 0.3 * with.dps));
    const auto state = std::ranges::find(both.chanceStates, "centralized loading projectiles", &ChanceState::var);
    REQUIRE(state != both.chanceStates.end());
    CHECK(state->chance == Approx(0.3));
    CHECK(state->event == "use");
    // By hand, its 1 s of every 4 s.
    const double none = run({{"centralized loading uptime", 0}}, loading).dps;
    CHECK(run(nlohmann::json::object(), loading).dps > none);
    CHECK(run(nlohmann::json::object(), loading).dps < both.dps);
}

TEST_CASE("Perched River: a Focus Blessing lost on each Spell Burst (owner, 2026-12-23)") {
    const char* loses = "Loses 1 stack of Focus Blessingwhen consuming Spell Burst";
    const char* burst = "+4 Max Spell Burst";
    auto dps = [&](const char* source, bool line) {
        return line ? quickSupport("Fire Burst", nullptr, 0, {}, {burst, source, loses}).dps : quickSupport("Fire Burst", nullptr, 0, {}, {burst, source}).dps;
    };
    // A gain on every hit keeps up with the bursts; one on 15% of them (within a Blessing's 10 s) does not, and no stack is left.
    const char* fast = "+100% chance to gain 1 stack of Focus Blessing on hit";
    const char* slow = "+15% chance to gain 1 stack of Focus Blessing on hit";
    CHECK(dps(fast, true) == Approx(dps(fast, false)));
    CHECK(dps(slow, true) / dps(slow, false) == Approx(1.0 / 1.2));   // 4 stacks of +5%
}

TEST_CASE("Frost Impact: waves of Ice Spikes, 3 more on a use that consumes a Demolisher Charge") {
    const SkillDpsResult plain = quickSupport("Frost Impact", nullptr, 0, {});
    REQUIRE(plain.dps > 0.0);
    // The share of its uses with a charge, one every 3 s; 3 of their 4 waves hit the dummy (owner's clip), worth 1 + 1.3 + 1.3^2.
    const double share = 1.0 / std::ceil(3.0 * plain.castsPerSecond - 1e-9);
    const double three = 1.0 + 1.3 + 1.69;
    auto each = [&](const SkillDpsResult& r) { return componentDps(r, "ice spike") / r.castsPerSecond / r.averageHit; };
    CHECK(each(plain) == Approx(1.0));
    auto ratio = [&](const char* support, int slot, std::initializer_list<const char*> lines) {
        return quickSupport("Frost Impact", support, slot, lines).dps / plain.dps;
    };
    const double worth = 1.0 - share + share * three;
    const char* none = "+0% additional damage for the supported skill";
    CHECK(ratio("Frost Impact: Chilling Surge (Noble)", 4, {none}) == Approx((1.0 + 2.0 * share) / worth));
    // Ice Cluster: its 3 waves come with a charge only and further out, and no wave gains damage.
    CHECK(ratio("Frost Impact: Ice Cluster (Magnificent)", 2, {none}) == Approx((1.0 + 2.0 * share) / worth));
    // Chilling Buildup's line multiplies with the card's for each wave.
    const double b = 1.3 * 1.42;
    CHECK(ratio("Frost Impact: Chilling Buildup (Noble)", 4, {"+42% additional Hit Damage for each wave of Ice Spikes launched by the supported skill"}) ==
          Approx((1.0 - share + share * (1.0 + b + b * b)) / worth));
    // Config: all 4 waves.
    CHECK(quickSupport("Frost Impact", nullptr, 0, {}, {}, {{"vars", {{"frost impact waves hitting", 4}}}}).dps / plain.dps ==
          Approx((1.0 - share + share * (three + 2.197)) / worth));
    // Which waves hit goes by the distance: each row is a use in the owner's clips (2027-01-02), at 0% and +108% Skill Area.
    auto waves = [&](double metres, std::initializer_list<const char*> area, const char* support) {
        return quickSupport("Frost Impact", support, 2, {none}, area, {{"vars", {{"metres from the dummy", metres}}}});
    };
    auto hitting = [](const SkillDpsResult& at) {
        std::string out;
        for (std::size_t i = 0; i < at.areas.at(0).copies.size(); ++i)
            if (at.areas[0].copies[i].hits) out += static_cast<char>('1' + i);
        return out;
    };
    using Seen = std::vector<std::pair<double, std::string>>;
    for (const auto& [metres, hit] : Seen{{0.93, "12"}, {4.13, "123"}, {5.99, "234"}, {8.94, "234"}, {10.73, "34"}, {13.23, "4"}, {16.27, "4"}, {18.0, ""}}) {
        INFO(metres);
        const SkillDpsResult at = waves(metres, {}, nullptr);
        CHECK(hitting(at) == hit);
        double charged = 0.0;
        for (const char wave : hit) charged += std::pow(1.3, wave - '1');
        CHECK(at.dps / plain.dps == Approx((hit.starts_with('1') * (1.0 - share) + share * charged) / worth));
        REQUIRE(at.areas.size() == 2);
        CHECK(at.areas[0].hitting == Approx(static_cast<double>(hit.size())));
        CHECK(at.areas[0].radius == Approx(3.5 * std::sqrt(2.2)));
        CHECK(at.areas[1].radius == Approx(3.5));
    }
    const char* more = "+108% Skill Area";
    for (const auto& [metres, hit] : Seen{{2.41, "123"}, {5.24, "1234"}, {6.32, "1234"}, {8.71, "234"}, {10.13, "234"}, {13.08, "34"}, {16.35, "4"}, {18.27, "4"}}) {
        INFO(metres);
        CHECK(hitting(waves(metres, {more}, nullptr)) == hit);
    }
    CHECK(parseModLine("The Ice Spikes generated by the supported skill will no longer deviate").mods.size() == 1);
    // Ice Cluster: 7 waves. Frozen Trajectory: all of them land where the first does, so all 4 hit at 4 m.
    CHECK(hitting(waves(14.58, {more}, "Frost Impact: Ice Cluster (Magnificent)")) == "34567");
    CHECK(hitting(waves(15.84, {more}, "Frost Impact: Ice Cluster (Magnificent)")) == "4567");
    for (const auto& [metres, hit] : Seen{{1.63, "1234"}, {6.73, "1234"}, {6.94, "234"}, {7.80, "234"}, {7.94, "34"}, {8.37, "34"}, {8.78, "4"}, {9.31, "4"}, {9.78, ""}, {10.89, ""}}) {
        INFO(metres);
        CHECK(hitting(waves(metres, {more}, "Frost Impact: Frozen Trajectory (Magnificent)")) == hit);
    }
    CHECK(ratio("Frost Impact: Frozen Trajectory (Magnificent)", 2, {none}) == Approx((1.0 - share + share * (three + 2.197)) / worth));
    // On a Frozen enemy each Frost-Seal, every 3 s, gives the charge back: in step with its own 3 s, so it is worth more with
    // Restoration Speed.
    const char* faster = "+300% Attack Speed";
    const nlohmann::json frozen = {{"flags", nlohmann::json::array({"frozen"})}};
    CHECK(quickSupport("Frost Impact", nullptr, 0, {}, {faster}, frozen).dps >= quickSupport("Frost Impact", nullptr, 0, {}, {faster}).dps - 1e-6);
    const char* restored = "+40% Demolisher Charge Restoration Speed";
    CHECK(quickSupport("Frost Impact", nullptr, 0, {}, {faster, restored}, frozen).dps > 1.02 * quickSupport("Frost Impact", nullptr, 0, {}, {faster, restored}).dps);
    // All its Physical Damage is Cold.
    CHECK(quickSupport("Frost Impact", nullptr, 0, {}, {"+50% additional Cold Damage"}).dps / plain.dps == Approx(1.5));
}

TEST_CASE("Crescent Slash: Rising: a Finisher that hits once, with Deterioration of its own") {
    const char* rising = "Crescent Slash: Rising (Noble)";
    const char* none = "+0% additional damage for the supported skill";
    const SkillDpsResult plain = quickSupport("Crescent Slash", nullptr, 0, {});
    const SkillDpsResult once = quickSupport("Crescent Slash", rising, 4, {none});
    // 2 points: 3 hits plain, one hit at +60% a point here; the Starters are the same.
    CHECK(componentDps(once, "combo starter 1") == Approx(componentDps(plain, "combo starter 1")));
    CHECK(componentDps(once, "combo finisher") / componentDps(plain, "combo finisher") == Approx((1.0 + 0.6 * 2.0) / 3.0));
    auto deterioration = [&](std::initializer_list<const char*> ring) {
        return quickSupport("Crescent Slash", rising, 4, {none}, ring);
    };
    const char* erosion = "Converts 100% of Physical Damage to Erosion Damage";
    const char* points = "+1 Combo Points gained from Combo Starters";
    // Under 4 points no stacks without a chance; at 4 the Finisher's 2 stacks at +65%, 60% of its hit each.
    CHECK(deterioration({erosion}).deteriorationDps == Approx(0.0));
    const SkillDpsResult four = deterioration({erosion, points});
    CHECK(four.deteriorationDps == Approx(componentDps(four, "combo finisher") * 2.0 * 0.6 * 1.65));
    // With a 100% chance every hit's stack too, the Finisher's at +65%.
    const SkillDpsResult all = deterioration({erosion, points, "+100% Deterioration Chance"});
    CHECK(all.deteriorationDps == Approx(0.6 * (all.hitDps + componentDps(all, "combo finisher") * (3.0 * 1.65 - 1.0))));
}

TEST_CASE("Savage Charge: Raid: the Strike at max stacks, only with a Demolisher Charge") {
    const char* none = "+0% additional damage for the supported skill";
    const SkillDpsResult plain = quickSupport("Savage Charge", nullptr, 0, {});
    const SkillDpsResult raid = quickSupport("Savage Charge", "Savage Charge: Raid (Noble)", 4, {none});
    // Every attack is a Charge: 5 of 5 instead of 5 of 6.
    CHECK(componentDps(raid, "charge") / componentDps(plain, "charge") == Approx(6.0 / 5.0));
    CHECK(componentDps(raid, "savage strike") > 0.0);
    // A charge restored in no time is there at every max: a Strike each 5 attacks, not 6.
    const char* quick = "+10000% Demolisher Charge Restoration Speed";
    const SkillDpsResult always = quickSupport("Savage Charge", "Savage Charge: Raid (Noble)", 4, {none}, {quick});
    const SkillDpsResult released = quickSupport("Savage Charge", nullptr, 0, {}, {quick});
    CHECK(componentDps(always, "savage strike") / componentDps(released, "savage strike") == Approx(6.0 / 5.0));
}

TEST_CASE("Ice Focus: Solemn Chill's damage over time, Flame Focus: Blast's crits") {
    auto focus = [](const char* skill, std::vector<nlohmann::json> supports, std::vector<std::string> ring) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Fire Burst";
        build["skills"]["active"] = nlohmann::json::array({{{"name", "Fire Burst"}, {"supports", nlohmann::json::array()}}});
        build["skills"]["passive"] = nlohmann::json::array({{{"name", skill}, {"level", 20}, {"supports", supports}}});
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", ring}});
        build["config"]["flags"] = nlohmann::json::array({"frostbitten"});
        return calculateMainSkillDps(loadBuild(gameData(), build)).focusDps;
    };
    const nlohmann::json chill = {{"name", "Ice Focus: Solemn Chill (Noble)"}, {"stars", 1}, {"lines", {"+28% additional Damage Over Time for the supported skill"}}};
    // 1.25 hits a second give 37.5 Pts, 75 at +100%, against the 80 it spends: up 75/80 of the time; past 80 all of it, never more.
    const double part = focus("Ice Focus", {nullptr, nullptr, nullptr, nullptr, chill}, {"+100% Focus Speed"});
    const double all = focus("Ice Focus", {nullptr, nullptr, nullptr, nullptr, chill}, {"+150% Focus Speed"});
    REQUIRE(part > 0.0);
    CHECK(focus("Ice Focus", {nullptr, nullptr, nullptr, nullptr, chill}, {"+190% Focus Speed"}) == Approx(all));
    CHECK(part / all == Approx(75.0 / 80.0));
    CHECK(focus("Ice Focus", {nullptr, nullptr, nullptr, nullptr, chill}, {"+150% Focus Speed", "+50% additional Damage Over Time"}) / all == Approx(1.5));
    CHECK(focus("Ice Focus", {nullptr, nullptr, nullptr, nullptr, chill}, {"+150% Focus Speed", "+50% additional Hit Damage"}) == Approx(all));
    // Blast: Melting Strike's 50% crits (+5000 Rating) add 40% of the Critical Strike Damage: x1.3 at 150%, x1.5 at 250%
    // (its small hit crits too).
    const nlohmann::json flint = {{"name", "Flame Focus: Flint (Magnificent)"}}, blast = {{"name", "Flame Focus: Blast (Noble)"}};
    const char* ignite = "+100% chance to Ignite targets";
    const double blasted = focus("Flame Focus", {nullptr, nullptr, flint, nullptr, blast}, {ignite});
    REQUIRE(blasted > 0.0);
    CHECK(focus("Flame Focus", {nullptr, nullptr, flint, nullptr, blast}, {ignite, "+100% Critical Strike Damage"}) / blasted ==
          Approx(1.5 / 1.3).epsilon(0.03));
    // Flint's Persistent tag: Persistent bonuses reach Melting Strike.
    CHECK(focus("Flame Focus", {nullptr, nullptr, flint, nullptr, nullptr}, {ignite, "+50% additional Persistent Damage"}) /
              focus("Flame Focus", {nullptr, nullptr, flint, nullptr, nullptr}, {ignite}) == Approx(1.5));
}

TEST_CASE("Lightning Beam: its Thunderbolts fire the Beam at your Cast Speed (owner's clips, 2026-12-23)") {
    auto run = [](const char* support, int slot, std::initializer_list<const char*> ring) {
        return quickSupport("Lightning Beam", support, slot, {}, ring);
    };
    auto beams = [](const SkillDpsResult& r) { return r.hitDps / r.averageHit - r.castsPerSecond; };   // more than your casts, a second
    // 2.01 casts a second: 3 up all the time, 10 Beams each 6 s, 19 frames apart; at 2.37, 16 frames apart: 11.
    const SkillDpsResult slow = run(nullptr, 0, {"+9% Cast Speed", "+20% additional Cast Speed"});
    REQUIRE(slow.castsPerSecond == Approx(2.0143).epsilon(0.001));
    CHECK(breakdownHas(slow, "Speed", "a Beam every 0.633 s"));
    const SkillDpsResult fast = run(nullptr, 0, {"+54% Cast Speed"});
    CHECK(breakdownHas(fast, "Speed", "a Beam every 0.533 s"));
    CHECK(beams(fast) > beams(slow));
    CHECK(beams(slow) == Approx(3.0 * 10.0 / 6.0).epsilon(0.15));
    // +1 Beam: one more Thunderbolt, no more Beams a cast.
    const SkillDpsResult four = run(nullptr, 0, {"+54% Cast Speed", "+1 Beams"});
    CHECK(beams(four) / beams(fast) == Approx(4.0 / 3.0).epsilon(0.1));
    // Aftershock's stay within the limit; Reverberation's do not count.
    CHECK(beams(run("Lightning Beam: Aftershock (Magnificent)", 2, {"+54% Cast Speed"})) == Approx(beams(fast)).epsilon(0.1));
}

TEST_CASE("Hammer of Ash: Quickfire: Ignite works faster on the burning Terra, 3 s from each charged use (owner, 2026-12-23)") {
    const char* fire = "Ember Projectiles leave a burning Terra on the ground after exploding. The effective speed of Ignite increases by 50% for enemies on the burning Terra";
    const char* none = "+0% additional damage for the supported skill";
    auto ignite = [&](const char* line) {
        const SkillDpsResult r = quickSupport("Hammer of Ash", "Hammer of Ash: Quickfire (Noble)", 4, {line}, {"+100% chance to Ignite targets", "Adds 10 - 30 Base Ignite Damage"});
        for (const AilmentDps& a : r.ailments)
            if (a.name == "ignite") return a.dps;
        return 0.0;
    };
    REQUIRE(ignite(none) > 0.0);
    const double gain = ignite(fire) / ignite(none);
    CHECK(gain > 1.4);
    CHECK(gain <= 1.5 + 1e-9);
}

TEST_CASE("Howling Gale's card leaves no line unread") {
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["main"] = "Howling Gale";
    build["skills"]["active"] = {{{"name", "Howling Gale"}, {"level", 20}, {"supports", nlohmann::json::array()}}};
    const BuildState b = loadBuild(gameData(), build);
    int seen = 0;
    for (const LineReport& l : b.lines)
        if (l.source == "Skill: Howling Gale") {
            INFO(l.line << " -> " << l.error);
            CHECK(l.ok);
            ++seen;
        }
    CHECK(seen >= 8);
    CHECK(calculateMainSkillDps(b).dps > 0.0);
}

TEST_CASE("Canvas supports' debuffs on the enemy: Scorched Earth, Feud, Infection, Spontaneous Combustion (2026-12-26)") {
    auto run = [](const char* skill, const char* support, const char* line, std::vector<std::string> gear = {}, const char* main = nullptr) {
        nlohmann::json active = nlohmann::json::array(
            {{{"name", skill}, {"level", 20}, {"supports", {{{"name", support}, {"stars", 1}, {"lines", {line}}}}}}});
        if (main) active.push_back({{"name", main}, {"level", 20}});
        if (std::string(skill) == "Corrosion Focus") active[0]["passive"] = true;   // worked out for its strike
        nlohmann::json build = attackBuild(false, false);
        build["skills"] = {{"main", main ? main : skill}, {"active", active}};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", gear}});
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    const char* none = "+0% additional damage for the supported skill";
    auto gain = [&](const char* skill, const char* support, const char* line, std::vector<std::string> gear = {}, const char* main = nullptr) {
        return run(skill, support, line, gear, main) / run(skill, support, none, gear, main);
    };
    const char* scorched = "+29% additional Fire Damage taken for enemies standing in the supported skill's Burning Terra";
    CHECK(gain("Flame Jet", "Flame Jet: Scorched Earth (Magnificent)", scorched) == Approx(1.29));
    // Its small Flame Terras (owner's clips, 2027-01-01): 2 bombs each 0.49 s, 1.5 s each, 3.4% of the Terra's damage over time.
    const SkillDpsResult jet = quickSupport("Flame Jet", "Flame Jet: Scorched Earth (Magnificent)", 2, {none}), bare = quickSupport("Flame Jet", nullptr, 0, {});
    REQUIRE(bare.dps > bare.hitDps);
    CHECK((jet.dps - jet.hitDps) / (bare.dps - bare.hitDps) == Approx(1.0 + 0.034 * 2 * 1.5 / 0.49));
    // On the enemy, so your other Fire skills have it too, a Cold one not.
    CHECK(gain("Flame Jet", "Flame Jet: Scorched Earth (Magnificent)", scorched, {}, "Path of Flames") == Approx(1.29));
    CHECK(gain("Flame Jet", "Flame Jet: Scorched Earth (Magnificent)", scorched, {}, "Icebound Beam") == Approx(1.0));
    // Headwind: the dummy counts as knocked back (owner's clips, 2027-01-01), for every skill that hits it.
    const char* headwind = "+50% Knockback Chance for this skill. +20% additional damage taken by enemies recently knocked back by this skill";
    CHECK(gain("Howling Gale", "Howling Gale: Headwind (Magnificent)", headwind) == Approx(1.2));
    CHECK(gain("Howling Gale", "Howling Gale: Headwind (Magnificent)", headwind, {}, "Icebound Beam") == Approx(1.2));
    CHECK(gain("Haunting Abomination", "Haunting Abomination: Feud (Magnificent)",
               "+18% additional damage taken by the enemy selected by the supported skill") == Approx(1.18));
    CHECK(gain("Corrosion Focus", "Corrosion Focus: Infection (Magnificent)",
               "-8% Elemental and Erosion Resistance for enemies when the supported skill hits. Lasts for 1 s") > 1.05);
    const char* combustion = "After Reaping an enemy on a Fire Terra, +21% additional damage taken by this enemy until it leaves the Fire Terra";
    CHECK(gain("Path of Flames", "Path of Flames: Spontaneous Combustion (Magnificent)", combustion) == Approx(1.0));
    CHECK(gain("Path of Flames", "Path of Flames: Spontaneous Combustion (Magnificent)", combustion,
               {"Reaps 0.5 s of Damage Over Time when dealing Damage Over Time. The effect has a 2 s Recovery Time against the same target"}) == Approx(1.21));
}

TEST_CASE("Mobility Skills worked out themselves take their own lines (coverage, 2026-12-26)") {
    const auto phantom = [](std::initializer_list<const char*> lines) { return quickSupport("Speed Phantom", nullptr, 0, {}, lines); };
    const SkillDpsResult plain = phantom({});
    REQUIRE(plain.castsPerSecond == Approx(1.0 / 3.0));
    CHECK(phantom({"+100% Cooldown Recovery Speed for Mobility Skills"}).castsPerSecond == Approx(2.0 / 3.0));
    // Bladerunner: 35% of +100% Movement Speed.
    const char* share = "35% of the bonuses for Movement Speed is also applied to the Cooldown Recovery Speed of Mobility skills";
    CHECK(phantom({share, "+100% Movement Speed"}).castsPerSecond / phantom({"+100% Movement Speed"}).castsPerSecond > 1.3);
    // Elegy of Immortality: two more casts held, for a Cold Start only.
    const SkillDpsResult charged = phantom({"+2 Max Mobility Skill Charges"});
    CHECK(charged.castsPerSecond == Approx(plain.castsPerSecond));
    CHECK(charged.openingCasts == 2);
    // Other skills take none of it.
    const SkillDpsResult hole = quickSupport("Black Hole", nullptr, 0, {});
    CHECK(quickSupport("Black Hole", nullptr, 0, {}, {"+100% Cooldown Recovery Speed for Mobility Skills"}).castsPerSecond == Approx(hole.castsPerSecond));

    // Dual Kismet: Star-Chasing Arrow, while the enemy is Distant.
    const char* arrow = "+5% additional Attack Speed for Mobility Skills if Attack Horizontal Projectiles have dealt damage to distant enemies recently";
    const ParseResult parsed = parseModLine(arrow);
    REQUIRE(parsed.mods.size() == 1);
    CHECK(parsed.mods[0].conditions.at(0).flag == "distant");
    CHECK(parsed.mods[0].requiredTags == bit(SkillTag::Mobility));
}

TEST_CASE("Focus Pts and Focus damage for enemies defeated (Grandmaster's Hands; Config enemies defeated per second)") {
    const auto run = [](const char* focus, std::vector<const char*> lines, double defeats) {
        std::ifstream in(std::string(TOB_DATA_DIR) + "/builds/Mia_Sage_2.json");
        nlohmann::json build = nlohmann::json::parse(in);
        build["skills"]["main"] = "True Flame Immolation";
        build["skills"]["passive"][3] = {{"name", focus}, {"supports", nlohmann::json::array()}};
        nlohmann::json ring = {{"slot", "Belt"}, {"name", "Test"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        if (defeats > 0.0) build["config"]["vars"]["enemies defeated per second"] = defeats;
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    const auto said = [](const SkillDpsResult& r, const std::string& text) {
        return std::ranges::any_of(r.breakdown.sections.at("DPS"), [&](const std::string& l) { return l.find(text) != std::string::npos; });
    };
    const char* pts = "Gains 5 Focus Pts for each enemy defeated";
    const char* next = "+5% additional damage for the next Focus Skill triggered for each enemy defeated. Stacks up to 8 time(s)";
    const SkillDpsResult plain = run("Corrosion Focus", {}, 0.0);
    CHECK(run("Corrosion Focus", {pts, next}, 0.0).focusDps == Approx(plain.focusDps));   // the dummy is never defeated
    // 65 Pts a second, and 5 x 3.
    CHECK(said(run("Corrosion Focus", {pts}, 3.0), "Corrosion Focus: 80 Focus Pts a second, 1.6 strikes a second"));
    // 1.3 strikes a second, 2.6 defeats: two of them before each strike. The cap: 8.
    CHECK(run("Corrosion Focus", {next}, 2.6).focusDps == Approx(run("Corrosion Focus", {}, 2.6).focusDps * 1.10).epsilon(1e-6));
    CHECK(run("Corrosion Focus", {next}, 100.0).focusDps == Approx(run("Corrosion Focus", {}, 100.0).focusDps * 1.40).epsilon(1e-6));
}

TEST_CASE("Costs of Attack and Terra Skills, and Frozen Lotus's none") {
    const auto spent = [](const char* skill, std::initializer_list<const char*> lines) { return quickSupport(skill, nullptr, 0, {}, lines).manaConsumedPerSecond; };
    const double strike = spent("Berserking Blade", {});
    REQUIRE(strike > 0.0);
    CHECK(spent("Berserking Blade", {"+100% Attack Skill Mana Cost"}) == Approx(strike * 2.0));
    CHECK(spent("Berserking Blade", {"-4 Attack Skill Cost"}) == Approx(spent("Berserking Blade", {"-4 Skill Cost"})));
    CHECK(spent("Berserking Blade", {"-99% Terra Skill Cost"}) == Approx(strike));
    CHECK(spent("Berserking Blade", {"Skills no longer cost Mana"}) == 0.0);
}

TEST_CASE("Triggered casts cost no Mana, an Activation Medium's included; Still Attack and Motionless use the skill (owner, 2026-12-31)") {
    const auto run = [](const char* skill, const char* medium, std::initializer_list<const char*> lines) { return quickSupport(skill, medium, 0, {}, lines); };
    const SkillDpsResult hand = run("Berserking Blade", nullptr, {});
    REQUIRE(hand.manaConsumedPerSecond > 0.0);
    for (const char* medium : {"Activation Medium: Still Attack", "Activation Medium: Motionless"}) {
        INFO(medium);
        CHECK(run("Berserking Blade", medium, {}).manaConsumedPerSecond > 0.0);
    }
    const SkillDpsResult spell = run("Chain Lightning", nullptr, {});
    REQUIRE(spell.manaConsumedPerSecond > 0.0);
    CHECK(run("Chain Lightning", "Activation Medium: Rhythm", {}).manaConsumedPerSecond == 0.0);
    CHECK(run("Chain Lightning", "Activation Medium: Lock On", {}).manaConsumedPerSecond > 0.0);   // you cast it
    // Triggers on top of your own casts: only yours cost.
    const SkillDpsResult both = run("Chain Lightning", nullptr, {"Triggers the Main Active Skill every 0.5 s"});
    CHECK(both.castsPerSecond == Approx(spell.castsPerSecond + 2.0));
    CHECK(both.manaConsumedPerSecond == Approx(spell.manaConsumedPerSecond));
}

TEST_CASE("Counts the build settles by itself: casts, projectiles, levels, ailments, Empower casts (coverage, 2026-12-29)") {
    const auto dps = [](const char* skill, std::initializer_list<const char*> lines) { return quickSupport(skill, nullptr, 0, {}, lines).dps; };
    // On the Sublime: 10 projectiles in 4 s are quickly there.
    CHECK(dps("Chromatic Shot", {"+2% additional Spell Projectile Damage for each Spell Projectile generated recently. Stacks up to 10 times"}) ==
          Approx(dps("Chromatic Shot", {}) * 1.2));
    // The kinds of ailment on the enemy, up to the cap: none here, then Ignite.
    const char* perAilment = "+50 Spell Critical Strike Rating per Ailment on enemies, up to +100";
    const ParseResult ailment = parseModLine(perAilment);
    REQUIRE(ailment.mods.size() == 1);
    CHECK(ailment.mods[0].per->var == "ailment types");
    // +1 to Spell Skill Level gives a step; +1 to every skill does not.
    const char* perLevel = "+5 Spell Critical Strike Rating and +10% Spell Critical Strike Rating for every +1 to Spell Skill Level. Stacks up to 10 time(s)";
    const auto crit = [](std::initializer_list<const char*> lines) { return quickSupport("Chromatic Shot", nullptr, 0, {}, lines).critChance; };
    CHECK(crit({perLevel}) == Approx(crit({})));
    CHECK(crit({perLevel, "+3 to Spell Skill Level"}) > crit({}) * 1.3);
    // Goddess of Knowledge: Spell Aggression Effect at the main skill's casts of the last 4 s, up to 10.
    const char* aggression = "+10% Spell Aggression Effect for every Main Spell Skill cast recently. Stacks up to 10 times";
    CHECK(dps("Chromatic Shot", {"Has Spell Aggression", aggression, "+300% Cast Speed"}) >
          dps("Chromatic Shot", {"Has Spell Aggression", "+300% Cast Speed"}) * 1.05);
    CHECK(parseModLine("+3% additional damage for each Empower or Defensive Skill cast recently. Stacks up to +4 time(s) (multiplies)").mods.at(0).per->maxSteps == 4.0);
}

TEST_CASE("Every Nth cast of the Main Attack Skill deals Double Damage (revived memory)") {
    const char* line = "+2% Attack Speed for every Main Attack Skill cast recently. Stacks up to 6 time(s). At max stacks, this skill is guaranteed to deal "
                       "Double Damage after every 4 cast(s) of the Main Attack Skill (except Sentry and Channeled Skills)";
    const ParseResult parsed = parseModLine(line);
    REQUIRE(parsed.mods.size() == 2);
    const SkillDpsResult plain = quickSupport("Berserking Blade", nullptr, 0, {}, {"+200% Attack Speed"});
    const SkillDpsResult with = quickSupport("Berserking Blade", nullptr, 0, {}, {"+200% Attack Speed", line});
    CHECK(with.doubleDamageChance == Approx(plain.doubleDamageChance + (1.0 - plain.doubleDamageChance) / 4.0));   // every 4th cast
    CHECK(with.castsPerSecond > plain.castsPerSecond);
    // Too slow to hold 6 in 4 s: its share of the speed, no Double Damage.
    const SkillDpsResult slow = quickSupport("Berserking Blade", nullptr, 0, {}, {"-50% additional Attack Speed", line});
    if (slow.castsPerSecond * 4.0 < 6.0) CHECK(slow.doubleDamageChance == Approx(plain.doubleDamageChance));
}

TEST_CASE("Having Deflection: held on the dummy with a source that needs no enemy hit") {
    const char* line = "+50% additional Projectile Damage while having Deflection";
    const auto dps = [](std::initializer_list<const char*> lines) { return quickSupport("Chromatic Shot", nullptr, 0, {}, lines).dps; };
    const double plain = dps({});
    CHECK(dps({line}) == Approx(plain));
    CHECK(dps({line, "Gains max stacks of Deflection if you haven't been hit recently"}) == Approx(plain * 1.5));
    CHECK(dps({line, "Gains max stacks of Deflection on Evade"}) == Approx(plain));   // the dummy never hits you
}

TEST_CASE("Non-crits, Wilt inflicted, Jumps and links left: counts the build settles (coverage, 2026-12-29)") {
    const auto run = [](const char* skill, std::initializer_list<const char*> lines) { return quickSupport(skill, nullptr, 0, {}, lines); };
    // Nether King: 4 non-crits in 4 s are nearly always there at +300% speed; none when every hit crits.
    const char* nonCrit = "+20% Critical Strike Damage per recent non-Critical Strike, up to 4 stacks";
    const double fast = run("Chromatic Shot", {"+300% Cast Speed"}).critMultiplier;
    CHECK(run("Chromatic Shot", {"+300% Cast Speed", nonCrit}).critMultiplier > fast + 0.7);
    CHECK(run("Chromatic Shot", {"+300% Cast Speed", nonCrit}).critMultiplier <= fast + 0.8 + 1e-9);
    const char* always = "+100000 Spell Critical Strike Rating";
    CHECK(run("Chromatic Shot", {always, nonCrit}).critMultiplier == Approx(run("Chromatic Shot", {always}).critMultiplier));
    // Shadowmaster: only with a chance to Wilt.
    const char* wilt = "1.2% Erosion Damage per stack of Wilt inflicted, stacking up to 60 times";
    CHECK(run("Wilt Spike", {"+200% Attack Speed", wilt, "+100% Wilt Chance"}).dps > run("Wilt Spike", {"+200% Attack Speed", "+100% Wilt Chance"}).dps * 1.05);
    // Another skill's Wilt counts once it is ticked for Full DPS (a player's report, 2027-01-02).
    const auto beside = [&](bool counts, bool ticked) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"] = {{"main", "Shadow Shot"},
                           {"active", {{{"name", "Shadow Shot"}, {"level", 20}},
                                       {{"name", "Wilt Spike"}, {"level", 20}, {"full_dps", ticked},
                                        {"supports", {{{"name", "Improved Corrosion"}, {"level", 20}}}}}}}};
        if (counts) build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {wilt}}});
        return calculateMainSkillDps(loadBuild(gameData(), build)).hitDps;
    };
    CHECK(beside(true, false) == Approx(beside(false, false)));
    CHECK(beside(true, true) > beside(false, true) * 1.01);
    // Chain Lightning: 2 Jumps still to come when it hits the one dummy.
    CHECK(run("Chain Lightning", {"+5% additional damage for every 1 Jump(s) remaining of the supported skill (multiplies)"}).dps ==
          Approx(run("Chain Lightning", {}).dps * 1.05 * 1.05));
    // Mind Control: 3 links and one a channeled stack (5), one on the dummy: 7 fewer.
    CHECK(run("Mind Control", {"+6% additional damage for this skill for every link less than maximum links"}).dps ==
          Approx(run("Mind Control", {}).dps * 1.42));
}

TEST_CASE("Shield Block to speed, Life consumed, Ignite and Reaping recently, Affliction Effect (coverage, 2026-12-29)") {
    const auto run = [](const char* skill, std::initializer_list<const char*> lines) { return quickSupport(skill, nullptr, 0, {}, lines); };
    // The Shields' affixes: both Block Chances together, fractions of a step too; the second speed of each line counts as well.
    const char* block = "+1% Attack Speed and Movement Speed for every 5% of Attack or Spell Block";
    const ParseResult parsed = parseModLine(block);
    REQUIRE(parsed.mods.size() == 2);
    CHECK(parsed.mods[1].stat == "MovementSpeed");
    const double attacks = run("Berserking Blade", {}).castsPerSecond;
    CHECK(run("Berserking Blade", {block}).castsPerSecond == Approx(attacks));
    CHECK(run("Berserking Blade", {block, "+40% Attack Block Chance", "+12% Spell Block Chance"}).castsPerSecond == Approx(attacks * 1.104));
    CHECK(run("Chromatic Shot", {"+1% Cast Speed and Skill Area for every 2% of Spell Block", "+20% Spell Block Chance"}).castsPerSecond ==
          Approx(run("Chromatic Shot", {}).castsPerSecond * 1.1));
    // Vigor Restitution: per 15% of Max Life consumed in 4 s, up to 20.
    const auto vigor = [](double consumed) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"] = {{"main", "Berserking Blade"}, {"active", {{{"name", "Berserking Blade"}, {"level", 20}}}}};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                                  {"lines", {"+1% additional damage (multiplies) for every 15% Max Life consumed recently, up to 20 time(s)"}}});
        build["config"]["vars"]["life consumed recently"] = consumed;
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    CHECK(vigor(150.0) == Approx(vigor(0.0) * std::pow(1.01, 10)));
    CHECK(vigor(900.0) == Approx(vigor(0.0) * std::pow(1.01, 20)));
    // Ignite inflicted: only the hits that Ignite, up to 6 of the last 4 s.
    const char* area = "+10% additional Skill Area for this skill for each time you inflict Ignite recently. Stacks up to 6 time(s)";
    CHECK(parseModLine(area).mods.at(0).per->var == "ignite inflicted recently");
    CHECK(run("Berserking Blade", {"Adds 50 - 50 Base Ignite Damage", "+100% Ignite Chance"}).igniteInflictsPerSecond > 0.0);
    CHECK(run("Berserking Blade", {}).igniteInflictsPerSecond == Approx(0.0));
    // Magmaskull: -6 a second for every +10% Affliction Effect; at 0 or less the dummy is not at max Affliction.
    const char* magma = "-6 Affliction Per Second for every +10% Affliction Effect";
    const std::initializer_list<const char*> dot = {"Adds 100 - 100 Base Trauma Damage", "+100% Trauma Chance", "+30 Affliction inflicted per second", "+60% Affliction Effect"};
    std::vector<std::string> with(dot.begin(), dot.end());
    const auto trauma = [&](std::vector<std::string> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"] = {{"main", "Berserking Blade"}, {"active", {{{"name", "Berserking Blade"}, {"level", 20}}}}};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        const SkillDpsResult r = calculateMainSkillDps(loadBuild(gameData(), build));
        return r.ailments.empty() ? 0.0 : r.ailments.front().dps;
    };
    const double full = trauma(with);
    with.push_back(magma);
    CHECK(full > trauma(with) * 1.2);
}

// Lines that counted nothing until 2026-12-30.
TEST_CASE("Lich's Dirge counts the non-Exclusive supports; Thunderclap's and Waiting Attack's Agility counts as consumed recently") {
    auto run = [](const char* main, std::initializer_list<const char*> lines, std::initializer_list<const char*> supports = {}, bool aura = false) {
        nlohmann::json slots = nlohmann::json::array(), ring = nlohmann::json::array();
        for (const char* s : supports) slots.push_back({{"name", s}, {"level", 20}});
        for (const char* l : lines) ring.push_back(l);
        nlohmann::json build = {{"items", {{{"slot", "Main Hand"}, {"name", "Test Blade"}, {"lines", {"178 - 178 Physical Damage", "1.5 Attack Speed"}}},
                                           {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", ring}}}},
                                {"skills", {{"main", main}, {"active", {{{"name", main}, {"level", 20}, {"supports", slots}}}}}}};
        if (aura) build["skills"]["passive"] = {{{"name", "Cruelty"}, {"level", 20}}};
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    const char* dirge = "+2% Aura Effect for each non-Exclusive Support Skill equipped, up to 50%";
    const auto supports = {"Steamroll", "Willpower", "Berserking Blade: Rampage (Noble)"};   // two and an Exclusive one
    CHECK(run("Berserking Blade", {dirge}, supports, true) == Approx(run("Berserking Blade", {"+4% Aura Effect"}, supports, true)));
    CHECK(run("Berserking Blade", {dirge}, supports, true) > run("Berserking Blade", {}, supports, true));
    // An Activation Medium is Exclusive too (owner, 2026-12-30).
    nlohmann::json mediums = {{"skills", {{"main", "Berserking Blade"}, {"active", {{{"name", "Berserking Blade"}, {"supports", {{{"name", "Steamroll"}}}}},
                                                                                    {{"name", "Timid"}, {"supports", {{{"name", "Activation Medium: Elite"}}, {{"name", "Extended Duration"}}}}}}}}}};
    CHECK(loadBuild(gameData(), mediums).config.var("non-exclusive support skill equipped") == 2.0);

    const char* gain = "Gains 1 stack of Agility Blessing on hit";
    const char* speed = "+3% Cast Speed for each time Agility Blessing was consumed recently. Stacks up to 12 time(s)";
    const char* clap = "If you have Agility Blessing stacks when casting the Main Skill, consumes 1 stack(s) of Agility Blessing to make that cast deal +35% additional Lightning Damage";
    const char* waiting = "Consumes all Agility Blessing every 8s. For each stack consumed, +5% additional damage in the next 8s";
    CHECK(run("Chain Lightning", {gain, clap, speed}) > run("Chain Lightning", {gain, clap}) * 1.05);
    CHECK(run("Chain Lightning", {gain, speed}) == Approx(run("Chain Lightning", {gain})));   // nothing consumed
    // 4 stacks every 8 s: 2 in the last 4 s on average.
    CHECK(run("Chain Lightning", {gain, waiting, speed}) == Approx(run("Chain Lightning", {gain, waiting, "+6% Cast Speed"})).epsilon(0.002));
}
