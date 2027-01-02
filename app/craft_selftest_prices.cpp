// The Crafter self-check, area "prices" (craft_selftest.h).
// Import from Game: the game log's price checks, each made into its item.
#include "craft_selftest.h"

#include "GameLog.h"
#include "HeroEditor.h"
#include "PriceCheck.h"

#include <set>
#include <fstream>
#include <iostream>

namespace {

// The owner's Goddess of Deception slate and Memory of Progress searches (2026-12-06), against their hover cards.
void checkMemorySlateChecks(const CraftData& data, const gamelog::PriceCheck& slate, const gamelog::PriceCheck& memory,
                            const gamelog::PriceCheck& memory20) {
    HeroEditor::setBaseStatTable(data.crafting.value("memory_base_stats", nlohmann::json::object()));
    check(gamelog::kindOf(slate) == gamelog::CheckKind::Slate && gamelog::kindOf(memory) == gamelog::CheckKind::Memory &&
              slate.lines.size() == 5 && slate.lines[0].stats == std::vector<long long>{11649, 352214} &&
              slate.lines[0].values == std::vector<double>{16, 16} && slate.lines[1].values == std::vector<double>{1} &&
              memory.base == 71003 && memory.lines.size() == 3 && memory.lines[0].part == 31 && memory.enhancement == 1 &&
              memory.traitLevel == 1 && !memory.revived && !memory.baseRevived,
          "price checks: a slate's talents (stats with values) and a memory's panel rows, base stat and affixes");
    std::vector<std::string> notes;
    const nlohmann::json m = gamelog::importMemoryCheck(memory, data, notes);
    for (const auto& n : notes) std::cout << "    memory note: " << n << "\n";
    std::cout << "    memory: " << m.dump() << "\n";
    const nlohmann::json mem = m.is_object() ? m["memory"] : nlohmann::json::object();
    auto rows = [&](const char* key) {
        std::string out;
        for (const auto& r : mem.value(key, nlohmann::json::array()))
            out += (out.empty() ? "" : " | ") + r.value("family", "") + " T" + r.value("tier", "") + " " + r["values"].dump();
        return out;
    };
    check(notes.empty() && m.value("name", "") == "Memory of Progress" && mem.value("rarity", -1) == 3 && mem.value("level", 0) == 1 &&
              mem.value("base", -1) == 3 && rows("fixed") + " / " + rows("random") == "+#% Minion Damage T3 [27.0] | +#% Max Energy Shield T3 [5.0] / ",
          "price check: Memory of Progress, Enhancement Level 1 (rarity from its base stat, 12), with its two affixes");
    // The same memory at Enhancement Level 20 with a random affix (its panel: base 23.7, random T3 +20% Minion Damage).
    notes.clear();
    const nlohmann::json m20 = gamelog::importMemoryCheck(memory20, data, notes);
    for (const auto& n : notes) std::cout << "    memory 20 note: " << n << "\n";
    std::cout << "    memory 20: " << m20.dump() << "\n";
    const nlohmann::json mem20 = m20.is_object() ? m20["memory"] : nlohmann::json::object();
    check(notes.empty() && memory20.enhancement == 20 && mem20.value("rarity", -1) == 3 && mem20.value("level", 0) == 20 &&
              mem20["fixed"].size() == 2 && mem20["random"].size() == 1 && mem20["random"][0].value("family", "") == "+#% Minion Damage" &&
              mem20["random"][0].value("tier", "") == "3" && mem20["random"][0]["values"] == nlohmann::json::array({20.0}),
          "price check: an Epic memory at Enhancement Level 20 (key 42), its random affix sent as _mt33");
    notes.clear();
    const nlohmann::json s = gamelog::importSlateCheck(slate, data, notes);
    for (const auto& n : notes) std::cout << "    slate note: " << n << "\n";
    std::cout << "    slate: " << s.dump() << "\n";
    check(s.is_object() && s.value("god", "") == "Goddess of Deception" && s["fixed"].size() == 2 && s["branded"].size() == 3 &&
              s["fixed"][0] == "+16% damage against Cursed enemies | +16% Curse Skill Area" &&
              s["branded"][0] == "+18% Damage Over Time" && s["branded"][1] == "+6% Wilt chance" &&
              s["branded"][2] == "+12% Reaping Duration" && notes.size() == 1,
          "price check: the Goddess of Deception slate's two Fixed and three Brand talents, from their stats and values");
}

// The owner's Fallen Starlight, Pedigree of Gods and A Corner of Divinity searches (2026-12-06): the slate by key 16,
// its talents from their stats and values, Pedigree's core talent on key 49.
void checkLegendarySlateChecks(const CraftData& data, const gamelog::PriceCheck& starlight, const gamelog::PriceCheck& pedigree,
                               const gamelog::PriceCheck& corner) {
    std::vector<std::string> notes;
    auto mods = [](const nlohmann::json& s) {
        std::string out;
        for (const auto& m : s.value("mods", nlohmann::json::array())) out += (out.empty() ? "" : " / ") + m.value("text", "");
        return out;
    };
    const nlohmann::json fs = gamelog::importSlateCheck(starlight, data, notes);
    const nlohmann::json pg = gamelog::importSlateCheck(pedigree, data, notes);
    const nlohmann::json cd = gamelog::importSlateCheck(corner, data, notes);
    for (const auto& n : notes) std::cout << "    legendary slate note: " << n << "\n";
    for (const auto* s : {&fs, &pg, &cd}) std::cout << "    " << s->value("name", "?") << ": " << mods(*s) << " " << s->value("core_talents", nlohmann::json()).dump() << "\n";
    check(notes.empty() && gamelog::kindOf(starlight) == gamelog::CheckKind::Slate && fs.value("name", "") == "Fallen Starlight (Lv86)" &&
              fs["mods"].size() == 4 && pg.value("slate", "") == "Pedigree of Gods" && pg["mods"].size() == 3 &&
              pg.value("core_talents", nlohmann::json()).size() == 1 && cd.value("slate", "") == "A Corner of Divinity" &&
              cd["mods"].size() == 2,
          "price check: Fallen Starlight, Pedigree of Gods (with its core talent) and A Corner of Divinity with their talents");
}

// The owner's three Nether King slates and the two Sparks (2026-12-06): Contamination, Banishment (Tangle) and
// Judgment with their Nether King and board talents; Sparks of Moth Fire's side, Prairie's.
void checkNetherKingChecks(const CraftData& data, const std::vector<gamelog::PriceCheck>& checks) {
    std::vector<std::string> notes;
    std::vector<nlohmann::json> made;
    for (std::size_t i = 8; i < 13; ++i) made.push_back(gamelog::importSlateCheck(checks[i], data, notes));
    for (const auto& n : notes) std::cout << "    nether king note: " << n << "\n";
    for (const auto& s : made) std::cout << "    " << s.dump() << "\n";
    const nlohmann::json& con = made[0];
    const nlohmann::json& ban = made[1];
    const nlohmann::json& jud = made[2];
    check(notes.empty() && con.value("divinity", "") == "Contamination" && con["fixed"] == nlohmann::json::array({"Immune to both Blinding and Weaken"}) &&
              con["branded"].size() == 3 && ban.value("divinity", "") == "Banishment" && ban.value("effect", "") == "Tangle" &&
              ban["fixed"] == nlohmann::json::array({"+18% Skill Area | +18% Minion Skill Area", "+15% Minion Critical Strike Damage"}) &&
              ban["branded"].size() == 3 && jud.value("divinity", "") == "Judgment" && jud["fixed"].size() == 2 &&
              jud["fixed"][0] == "+7% Fire Resistance" && jud["branded"].size() == 3,
          "price check: three Nether King slates, each Divinity with its Fixed and Brand talents (Banishment's Tangle)");
    check(made[3].value("slate", "") == "Sparks of Moth Fire" && made[3].value("side", "") == "Up" &&
              made[4].value("slate", "") == "When Sparks Set the Prairie Ablaze" && made[4].value("side", "") == "All",
          "price check: Sparks of Moth Fire with its side, When Sparks Set the Prairie Ablaze");
}

// The owner's Tartarus skill searches (2026-12-06): Origin Tartarus: Ice Shot III, Frost Spike III and Thunder Spike
// III with their two supports each; two Legendary letters (Lone Wolf, Witch Rat) with their Initial Skills.
void checkTartarusChecks(const CraftData& data, const std::vector<gamelog::PriceCheck>& checks) {
    std::vector<nlohmann::json> made;
    std::vector<std::string> notes;
    for (std::size_t i = 13; i < 18; ++i) {
        std::vector<std::string> own;
        made.push_back(gamelog::importTartarusCheck(checks[i], data, own));
        for (const auto& n : own) std::cout << "    tartarus note: " << n << "\n";
        notes.insert(notes.end(), own.begin(), own.end());
        std::cout << "    tartarus: " << made.back().dump() << "\n";
    }
    auto supports = [](const nlohmann::json& e) { return e.is_object() ? e.value("supports", nlohmann::json::array()).size() : 0; };
    check(gamelog::kindOf(checks[15]) == gamelog::CheckKind::Tartarus && made[2].value("name", "") == "Origin Tartarus: Ice Shot III" &&
              made[3].value("name", "") == "Tartarus: Frost Spike III" && made[4].value("name", "") == "Tartarus: Thunder Spike III" &&
              supports(made[2]) == 2 && supports(made[3]) == 2 && supports(made[4]) == 2 &&
              notes.empty(),
          "price check: Tartarus skills with their two supports each");
    auto letter = [](const nlohmann::json& e) { return e.is_object() ? e.value("letter", nlohmann::json::object()) : nlohmann::json::object(); };
    check(letter(made[0]).value("title", "") == "Lone Wolf Follower" && letter(made[0]).value("rarity", "") == "Legendary" &&
              letter(made[0]).value("slots", 0) == 2 && made[0]["innate"].value("name", "") == "Tartarus: Wilt Spike III" &&
              made[0]["innate"]["supports"] == nlohmann::json::array({"Improved Corrosion", "Additional Ignite"}) &&
              letter(made[1]).value("title", "") == "Witch Rat Follower" &&
              made[1]["innate"]["supports"] == nlohmann::json::array({"Fortify Line", "Deep Wounds"}),
          "price check: Legendary Lone Wolf and Witch Rat letters with their Initial Skills and supports (as their cards)");
    std::vector<std::string> magicNotes;
    const nlohmann::json magic = gamelog::importTartarusCheck(checks[18], data, magicNotes);
    std::cout << "    magic letter: " << magic.dump() << "\n";
    check(magicNotes.empty() && letter(magic).value("title", "") == "Lone Wolf Follower" && letter(magic).value("rarity", "") == "Magic" &&
              magic["innate"].value("name", "") == "Tartarus: Raging Warcry I",
          "price check: a Magic Lone Wolf letter (396200) with its Initial Skill");
}

// The owner's searches of 2026-12-06 16:13-16:24: a ring and a Priceless wand with base affixes (_mt1), the wand's TOWER
// Sequence line (_mt41), Old King's Crowns with two-stat lines sent with one value, a corroded Malign Embrace and Lone
// Walker's Boots with a Mutation (_mt2).
void checkPricelessChecks(const CraftData& data, const std::vector<gamelog::PriceCheck>& checks) {
    std::vector<gamelog::Imported> made;
    for (std::size_t i = 20; i < 26; ++i) {
        made.push_back(gamelog::importPriceCheck(checks[i], data));
        for (const auto& n : made.back().notes) std::cout << "    search " << i << " note: " << n << "\n";
        std::cout << "    search " << i << ": " << made.back().slot << " " << made.back().craft.dump() << "\n";
    }
    const bool noNotes = std::all_of(made.begin(), made.end(), [](const gamelog::Imported& m) { return m.notes.empty(); });
    const nlohmann::json& ring = made[0].craft;
    const nlohmann::json& wand = made[5].craft;
    check(noNotes && ring["base_affixes"].size() == 1 && ring["base_affixes"][0].value("text", "") == "+(6–8)% Attack and Cast Speed" &&
              wand.value("ilvl", 0) == 100 && wand["base_affixes"].size() == 1 &&
              wand.value("tower", nlohmann::json::object()).value("text", "") == "Main Skill is supported by Lv. 20 Overload" &&
              wand["prefixes"].size() == 3 && wand["suffixes"].size() == 3 && wand["suffixes"][1]["values"] == nlohmann::json::array({38.0, 38.0}),
          "price check: Priceless ring and wand with their base affixes (_mt1), the wand's TOWER line (_mt41), a two-stat line's one value");
    check(made[4].craft.value("corrosion", "") == "mutation" &&
              made[4].craft["legendary"].value("mutation", nlohmann::json::object()).value("text", "") == "Has Hasten" &&
              made[3].craft.value("corrosion", "") == "void" && made[1].craft.value("ilvl", 0) == 82,
          "price check: Lone Walker's Boots' Mutation (_mt2), a Void Malign Embrace, a T3-T7 crown keeps its item level 82");
    gamelog::PriceCheck low = checks[25];   // the wand's search with a lower Item Level row: its T0 lines need 100
    low.level = 86;
    check(gamelog::importPriceCheck(low, data).craft.value("ilvl", 0) == 100, "price check: the item level its tiers need, over a lower search");
}

// The owner's searches of 2026-12-06 16:51-16:53: two Vorax limbs with grafted organs, Ralph's Laws made from First
// Aember (the panel's own search first, then the owner's), and a Memory of Progress the same way.
void checkVoraxAemberChecks(const CraftData& data, const std::vector<gamelog::PriceCheck>& checks) {
    const gamelog::Imported head = gamelog::importPriceCheck(checks[30], data);
    const gamelog::Imported chest = gamelog::importPriceCheck(checks[33], data);
    const nlohmann::json headOrgan = head.craft.is_object() ? head.craft.value("organ", nlohmann::json::object()) : nlohmann::json::object();
    const nlohmann::json chestOrgan = chest.craft.is_object() ? chest.craft.value("organ", nlohmann::json::object()) : nlohmann::json::object();
    const nlohmann::json headLines = headOrgan.value("lines", nlohmann::json::array());
    const nlohmann::json chestLines = chestOrgan.value("lines", nlohmann::json::array());
    check(head.notes.empty() && headOrgan.value("legendary", "") == "Howling Wind" && headLines.size() == 1 &&
              headLines[0].value("text", "").starts_with("[Gale]") && headLines[0].value("at", -1) == 2 &&
              chest.notes.empty() && chestOrgan.value("legendary", "") == "Silent Avowal" && chestLines.size() == 2 &&
              chestLines[0].value("text", "") == "Absolve My Sin" && chestLines[1].value("text", "") == "Wield My Sword" &&
              chestLines[1].value("at", -1) == 1,
          "price check: Vorax limbs' grafted organs (a Head's [Gale] by its core talent id, a Chest's two Silent Avowal lines)");
    const gamelog::Imported ralph = gamelog::importPriceCheck(checks[32], data);
    const nlohmann::json lines = ralph.craft.is_object() ? ralph.craft["legendary"].value("lines", nlohmann::json::array()) : nlohmann::json::array();
    std::string upgraded;
    for (const auto& l : lines) upgraded += l.value("corroded", false) ? "T0 " : "T1 ";
    std::cout << "    Ralph's Laws: " << upgraded << "\n";
    check(checks[32].refines(checks[31]) && !checks[33].refines(checks[32]) && ralph.craft.value("corrosion", "") == "aember" &&
              ralph.craft["legendary"].value("aember", nlohmann::json::array()).size() == 2 && upgraded == "T0 T1 T0 T0 ",
          "price check: Ralph's Laws from First Aember with three upgraded lines (as its card), its panel's own search replaced");
    std::vector<std::string> notes;
    const nlohmann::json memory = gamelog::importMemoryCheck(checks[35], data, notes);
    const std::string fixed = memory.is_object() ? memory["memory"]["fixed"].dump() : "";
    std::cout << "    Memory of Progress: " << fixed << "\n";
    check(checks[35].refines(checks[34]) && notes.empty() && fixed.find("Ignite") != std::string::npos,
          "price check: a memory's two-line fixed affix (Immune to Ignite), its panel's own search replaced");
    // A revived Ultimate Memory of Progress at 50 (17:04): T0 "+128% Critical Strike Rating" (memory_tiers_owner.json),
    // its base stat sent as the plain 30 (its card: +48%, boosted).
    std::vector<std::string> revivedNotes;
    const nlohmann::json revived = gamelog::importMemoryCheck(checks[37], data, revivedNotes);
    const nlohmann::json m = revived.is_object() ? revived["memory"] : nlohmann::json::object();
    std::cout << "    revived Memory of Progress: " << m.dump() << "\n";
    for (const auto& n : revivedNotes) std::cout << "    revived note: " << n << "\n";
    const nlohmann::json first = m.value("fixed", nlohmann::json::array()).empty() ? nlohmann::json::object() : m["fixed"][0];
    check(checks[37].refines(checks[36]) && m.value("fixed", nlohmann::json::array()).size() == 2 &&
              first.value("family", "") == "+#% Critical Strike Rating" && first.value("tier", "") == "0" &&
              m.value("rarity", 0) == 4 && m.value("level", 0) == 50 && m.value("base_boost", false) && revivedNotes.empty() &&
              revived.value("revival", nlohmann::json::object()).value("text", "").starts_with("[Artificial Moon: Progress]"),
          "price check: a revived memory's T0 fixed affix (a tier tlidb lacks), its boosted base stat sent as the plain value");
    // Revived Memories of Origin (17:13): Artificial Moon: Progress (its card), and two Revived Affixes sent by a stat
    // with their numbers, read from the text that holds them.
    std::string revivals;
    for (std::size_t i : {38, 39, 40, 41, 42, 43}) {
        std::vector<std::string> n;
        const nlohmann::json e = gamelog::importMemoryCheck(checks[i], data, n);
        const nlohmann::json r = e.is_object() ? e.value("revival", nlohmann::json::object()) : nlohmann::json::object();
        revivals += r.value("text", "").substr(0, 24) + " " + r.value("values", nlohmann::json::array()).dump() + " / ";
        for (const auto& note : n) std::cout << "    Origin revival note: " << note << "\n";
    }
    std::cout << "    Origin revivals: " << revivals << "\n";
    std::vector<std::string> slotNotes;   // "_mt50_10035_4_2_d1_0": the Epic Discipline Base Trait slot (its card)
    const nlohmann::json slot = gamelog::importMemoryCheck(checks[44], data, slotNotes);
    check(slot.is_object() && slot.value("revival", nlohmann::json::object()).value("text", "").find("Epic or lower Discipline Memory") != std::string::npos &&
              slotNotes.size() == 1,
          "price check: a Base Trait slot revival by its rarity and memory type digits (Epic, Discipline), its unsent roll a check");
    std::vector<std::string> olderNotes;
    const nlohmann::json older = gamelog::importMemoryCheck(checks[38], data, olderNotes);
    const std::string olderFixed = older.is_object() ? older["memory"]["fixed"].dump() : "";
    check(olderFixed.find("Spell Block Chance\",\"tier\":\"1\",\"values\":[26.0]") != std::string::npos && olderNotes.size() == 1,
          "price check: an older memory's roll no tier holds (+26% Spell Block Chance) is kept at the nearest tier, with a check");
    check(revivals == "[Artificial Moon: Progre [] / +2% Attack Speed for eve [] / Every 10 time(s) Lightni [5.0] / [+1 Max Youga Count in t [] / [Approaching Nightfall]  [] / [Artificial Moon: Origin [] / ",
          "price check: a memory's Revived Affix: Artificial Moon by its id, others by their stat (TLI Companion) or their numbers");
}

// A memory searched without its Enhancement Level, as the panel's own first search is: its base stat fits several rarities,
// and the affixes searched with it choose (a player's Magic memories came in red and yellow, 2027-01-02). `epic` gives two
// Fixed Affixes an Epic can hold.
void checkUnsearchedLevel(const CraftData& data, const gamelog::PriceCheck& epic) {
    bool warned = false;   // the last one read: affixes may be missing
    auto read = [&](long long base, int nn, double value, std::size_t fixed, int enhancement = 0) {
        gamelog::PriceCheck c;
        c.category = 42;
        c.base = base;
        c.enhancement = enhancement;
        gamelog::PriceCheck::Line stat;
        stat.part = 31;
        stat.stat = data.affixStats["memory_base"][std::to_string(nn)][0].get<long long>();
        stat.values = {value};
        c.lines.push_back(stat);
        for (const auto& l : epic.lines)
            if (l.part == 32 && c.lines.size() <= fixed) c.lines.push_back(l);
        std::vector<std::string> notes;
        const nlohmann::json m = gamelog::importMemoryCheck(c, data, notes)["memory"];
        warned = std::any_of(notes.begin(), notes.end(), [](const auto& n) { return n.find("affixes that were not searched") != std::string::npos; });
        return std::pair{m.value("rarity", -1), m.value("level", 0)};
    };
    const std::pair magic20{1, 20}, magic13{1, 13}, epic14{3, 14}, normal10{0, 10}, ultimate50{4, 50}, ultimate10{4, 10};
    check(read(71001, 3, 50, 0) == magic20 && read(71002, 10, 220, 0) == magic13 && read(71003, 12, 15, 0) == magic13 &&
              read(71001, 3, 30, 0) == normal10,
          "price check: a memory searched without its level or any affix is the lowest rarity its base stat fits");
    check(read(71001, 3, 50, 2) == epic14 && read(71001, 3, 110, 0) == ultimate50 && read(71001, 3, 50, 0, 10) == ultimate10,
          "price check: two Fixed Affixes make it an Epic; a searched level or a value only one rarity has still decides");
    const bool magic = (read(71002, 10, 220, 0), warned), normal = (read(71001, 3, 30, 0), warned), full = (read(71001, 3, 50, 2), warned);
    check(magic && !normal && !full, "price check: a memory with room for more affixes than were searched says so; a Normal or a full one does not");
}

// "+2 to Hero Trait Level" comes only as the panel's Trait Level (FL4K's report, 2026-12-23: ">=4"): the owner's revived
// Epic Memory of Origin at 40 (Trait Level 2) with one Fixed Affix taken out and the row two higher, as worn on the Hero tab.
void checkTraitLevelAffix(const CraftData& data, const gamelog::PriceCheck& epic) {
    gamelog::PriceCheck c = epic;
    for (auto l = c.lines.begin(); l != c.lines.end(); ++l)
        if (l->part == 32) {
            c.lines.erase(l);
            break;
        }
    auto traitRows = [&](int traitLevel, std::size_t& notes) {
        c.traitLevel = traitLevel;
        std::vector<std::string> n;
        const nlohmann::json m = gamelog::importMemoryCheck(c, data, n);
        notes = n.size();
        int rows = 0;
        for (const auto& r : m["memory"]["fixed"])
            if (r.value("family", "").find("to Hero Trait Level") != std::string::npos && r.value("tier", "") == "1") ++rows;
        return rows;
    };
    // Without the row the missing affix has a note of its own, which the affix's replaces.
    std::size_t plain = 0, plus = 0, unsaid = 0;
    const int without = traitRows(2, plain), with = traitRows(4, plus), none = traitRows(0, unsaid);
    check(epic.traitLevel == 2 && epic.enhancement == 40 && without == 0 && with == 1 && none == 0 && plus == plain && unsaid == plain + 1,
          "price check: a memory's +2 to Hero Trait Level affix from its Trait Level row, and a note when that row is not searched");
    // The affix is one the Hero tab offers: its pool holds the same family at T1.
    std::vector<std::string> n;
    c.traitLevel = 4;
    const nlohmann::json row = gamelog::importMemoryCheck(c, data, n)["memory"]["fixed"].back();
    bool offered = false;
    for (const auto& r : data.crafting["hero_memories"]["Memory of Origin"]["Fixed Affix"])
        offered |= r.value("tier", "") == row.value("tier", "") && familyKey(QString::fromStdString(r.value("text", ""))).toStdString() == row.value("family", "");
    check(offered, "price check: the +2 to Hero Trait Level row is one of the memory's Fixed Affixes");
}

// Dev: TOB_PRICE_DUMP=<log> prints what each price check in that log makes, with its notes.
void dumpPriceChecks(const CraftData& data, const char* path) {
    std::ifstream in(path, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    for (const gamelog::PriceCheck& c : gamelog::priceChecks(text)) {
        std::vector<std::string> notes;
        nlohmann::json made;
        switch (gamelog::kindOf(c)) {
        case gamelog::CheckKind::Memory: made = gamelog::importMemoryCheck(c, data, notes); break;
        case gamelog::CheckKind::Slate: made = gamelog::importSlateCheck(c, data, notes); break;
        case gamelog::CheckKind::Tartarus: made = gamelog::importTartarusCheck(c, data, notes); break;
        case gamelog::CheckKind::Gear: {
            gamelog::Imported i = gamelog::importPriceCheck(c, data);
            notes = i.notes;
            made = i.craft;
            break;
        }
        }
        std::cout << "== " << c.time << " category " << c.category << " base " << c.base << " legendary " << c.legendary << "\n  "
                  << made.dump() << "\n";
        for (const std::string& n : notes) std::cout << "  note: " << n << "\n";
    }
}

// Price checks (owner, 2026-12-06): the owner's two searches with every row ticked, a Dark Gaze Scepter and a Coldness
// Tracer's Tear, against the owner's screenshots of them; a search still being written is not read yet.
void checkPriceChecks(const Selftest& self) {
    const CraftData& data = self.data;
    if (const char* dump = env("TOB_PRICE_DUMP")) dumpPriceChecks(data, dump);
    std::ifstream in(self.priceCheckLog, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto checks = gamelog::priceChecks(text);
    check(checks.size() == 46 && checks[0].base == 2219 && checks[0].level == 86 && checks[0].energy == 55 &&
              checks[0].lines.size() == 6 && checks[0].time == "2026.12.06-14.08.22" && checks[1].legendary == 113277 &&
              checks[1].lines.size() == 4 && !checks[1].corroded,
          "price checks: the log's searches with their base or legendary, level, Energy and lines");
    if (checks.size() < 46) return;
    {   // The owner's second Fallen Starlight (2026-12-06): "101070016_487289" is two stats (Immune to Wilt), not a value.
        std::vector<std::string> notes;
        const nlohmann::json fs = gamelog::importSlateCheck(checks[26], data, notes);
        const nlohmann::json rs = gamelog::importSlateCheck(checks[27], data, notes);
        std::cout << "    second Fallen Starlight: " << fs.dump() << "\n";
        const std::string mods = fs.is_object() ? fs["mods"].dump() : "";
        check(notes.empty() && fs.is_object() && fs["mods"].size() == 4 && mods.find("Immune to Wilt") != std::string::npos &&
                  rs.value("slate", "") == "Residence of Stars",
              "price check: a Fallen Starlight's two-stat talent with no value (Immune to Wilt); Residence of Stars");
        // A Pedigree of Gods with two core talents: Three Birds with One Stone on a talent row, Gale on the last.
        const nlohmann::json pg = gamelog::importSlateCheck(checks[28], data, notes);
        std::cout << "    double-core Pedigree: " << pg.dump() << "\n";
        check(notes.empty() && pg.value("core_talents", nlohmann::json()) == nlohmann::json::array({"Three Birds with One Stone", "Gale"}) &&
                  pg["mods"].size() == 2,
              "price check: a Pedigree of Gods with two core talents (one on a talent row)");
        // A Corner of Divinity whose last talent mixes the two forms: "110140002_GetEffectScale[]*8_210150448_-80".
        const nlohmann::json cd = gamelog::importSlateCheck(checks[29], data, notes);
        std::cout << "    second Corner: " << cd.dump() << "\n";
        check(notes.empty() && cd["mods"].size() == 2 && cd["mods"].dump().find("transferred to a random Minion") != std::string::npos,
              "price check: A Corner of Divinity's talent sent half as a scale and half as a value");
    }
    checkPricelessChecks(data, checks);
    checkVoraxAemberChecks(data, checks);
    checkTraitLevelAffix(data, checks[40]);
    checkUnsearchedLevel(data, checks[40]);
    {   // The owner's Magic Girdle (2026-12-06): its Blending Ritual Bunch by the core talent's id, and six crafted lines.
        const gamelog::Imported belt = gamelog::importPriceCheck(checks[19], data);
        for (const auto& n : belt.notes) std::cout << "    belt note: " << n << "\n";
        std::cout << "    belt: " << belt.craft.dump() << "\n";
        const nlohmann::json craft = belt.craft.is_object() ? belt.craft : nlohmann::json::object();
        check(belt.notes.empty() && belt.slot == "Belt" && craft.value("prefixes", nlohmann::json::array()).size() == 3 &&
                  craft.value("suffixes", nlohmann::json::array()).size() == 3 &&
                  craft.value("blending", nlohmann::json::object()).value("text", "").starts_with("[Bunch]"),
              "price check: a belt's Blending Ritual (Bunch, by its core talent) and its six lines");
    }
    {   // The owner's corroded Eternal Sun (2026-12-26): its aromatic Blending Ritual by its stat ("871791744_mt37").
        const gamelog::Imported sun = gamelog::importPriceCheck(checks[45], data);
        for (const auto& n : sun.notes) std::cout << "    Eternal Sun note: " << n << "\n";
        const nlohmann::json craft = sun.craft.is_object() ? sun.craft : nlohmann::json::object();
        check(sun.notes.empty() && sun.slot == "Belt" &&
                  craft.value("blending", nlohmann::json::object()).value("text", "").starts_with("[Divine Grace] Changes"),
              "price check: a legendary belt's aromatic Blending Ritual (Divine Grace)");
        // Every other medium and aromatic ritual, by its stat in that search's place, finds its own text.
        const nlohmann::json rituals = data.affixStats.value("blending", nlohmann::json::object());
        std::set<std::string> found;
        for (const auto& [id, stats] : rituals.items()) {
            gamelog::PriceCheck other = checks[45];
            for (auto& line : other.lines)
                if (line.part == 37) line.stat = stats[0].get<long long>(), line.part = id.starts_with("34") ? 34 : 37;
            const gamelog::Imported belt = gamelog::importPriceCheck(other, data);
            if (belt.craft.is_object() && belt.craft.contains("blending")) found.insert(belt.craft["blending"].value("text", ""));
            else std::cout << "    no Blending Ritual for " << id << "\n";
        }
        check(rituals.size() == 42 && found.size() == rituals.size(), "price check: each medium and aromatic Blending Ritual by its stat");
    }
    checkTartarusChecks(data, checks);
    checkNetherKingChecks(data, checks);
    checkMemorySlateChecks(data, checks[2], checks[3], checks[4]);
    checkLegendarySlateChecks(data, checks[5], checks[6], checks[7]);
    const gamelog::Imported scepter = gamelog::importPriceCheck(checks[0], data);
    for (const auto& n : scepter.notes) std::cout << "    scepter note: " << n << "\n";
    auto row = [&](const char* side, std::size_t i) {
        const auto& list = scepter.craft.is_object() ? scepter.craft.value(side, nlohmann::json::array()) : nlohmann::json::array();
        return i < list.size() ? std::to_string(list[i].value("family", 0LL)) + " T" + list[i].value("tier", "") + " " +
                                     list[i].value("values", nlohmann::json::array()).dump()
                               : std::string();
    };
    std::cout << "    scepter: " << row("prefixes", 0) << " | " << row("prefixes", 1) << " | " << row("prefixes", 2) << " | "
              << row("suffixes", 0) << " | " << row("suffixes", 1) << " | " << row("suffixes", 2) << "\n";
    check(scepter.slot == "Main Hand" && scepter.notes.empty() && scepter.energy == 55 &&
              scepter.craft.value("base", "") == "Dark Gaze Scepter" && scepter.craft.value("ilvl", 0) == 86 &&
              row("prefixes", 0) == "1093400 T3 [41.0]" && row("prefixes", 1) == "1303403 T1 [0.16]" &&
              row("prefixes", 2) == "1153405 T2 []" && row("suffixes", 0) == "1403400 T1 []" &&
              row("suffixes", 1) == "1163403 T1 [68.0]" && row("suffixes", 2) == "1403411 T1 [99.0]",
          "price check: the scepter's six lines by their stat ids, each at the tier its roll fits (as its card shows)");
    const gamelog::Imported tear = gamelog::importPriceCheck(checks[1], data);
    for (const auto& n : tear.notes) std::cout << "    tear note: " << n << "\n";
    const nlohmann::json lines = tear.craft.is_object() ? tear.craft["legendary"].value("lines", nlohmann::json::array()) : nlohmann::json();
    std::cout << "    tear: " << lines.dump() << "\n";
    check(tear.slot == "Amulet" && tear.notes.empty() && tear.craft.value("kind", "") == "legendary" &&
              tear.craft["legendary"].value("name", "") == "Coldness Tracer's Tear" && lines.size() == 4 &&
              lines[0]["values"] == nlohmann::json::array() && lines[1]["values"] == nlohmann::json::array({15.0}) &&
              lines[2]["values"] == nlohmann::json::array({44.0}) &&
              std::none_of(lines.begin(), lines.end(), [](const nlohmann::json& l) { return l.value("corroded", false); }),
          "price check: the legendary's four lines by their stat ids, normal (the panel's Corroded: NO)");
    gamelog::PriceCheck corroded = checks[1];
    corroded.corroded = true;
    const gamelog::Imported told = gamelog::importPriceCheck(corroded, data);
    check(told.notes.empty() && told.craft.is_object() && told.craft.value("corrosion", "") == "void",
          "price check: Corroded YES with no corroded line is a Void corrosion, with no check");
    corroded.lines[1].values = {18};   // +(16-20)% Elemental Resistance: only its corroded version
    const gamelog::Imported arrogance = gamelog::importPriceCheck(corroded, data);
    check(arrogance.notes.empty() && arrogance.craft.is_object() && arrogance.craft.value("corrosion", "") == "arrogance",
          "price check: one line rolled as its corroded version makes an Arrogance corrosion");
    const std::size_t lastEnd = text.rfind("----Socket SendMessage End----");
    check(gamelog::priceChecks(text.substr(0, lastEnd)).size() == 45, "price check: a search still being written is not read yet");
}

} // namespace

void selftestPrices(const Selftest& self) {
    checkPriceChecks(self);
}
