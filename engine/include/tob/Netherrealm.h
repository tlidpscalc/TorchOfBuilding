#pragma once

#include "tob/Defence.h"

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <array>
#include <optional>
#include <vector>

namespace tob {

struct GameData;

// A Netherrealm map against the build (owner, 2026-12-25): what its monsters' level, its map modifiers, Compasses and
// Probes do to DPS and defences. The build itself is never changed: each side is a copy worked out by the usual calculation.
// The enemy's resistances and Armor stay the Config's (owner: assumed the same on maps); monsters' Life is not known, so
// more Life only says how many times as long a kill takes.

// The game's ranks of monsters, as bits. tlidb: "Elite monsters include rare monsters and bosses", so Normal and Magic are none.
inline constexpr unsigned kNormalRank = 1, kMagicRank = 2, kRareRank = 4, kBossRank = 8, kEveryRank = 15;

// One map line, as the game writes it ("-30% additional Cold Damage for you") and what it does here.
struct MapLine {
    enum class Kind {
        Counted,       // in the numbers: `lines`, `damageFactor` or `lifeFactor`
        NotCounted,    // a combat effect the calculation does not have; `note` says why
        NoEffect,      // drops, extra monsters and the like
        Unreadable,    // the game's log gives a key in place of the text, or the game runs in another language
    };
    Kind kind = Kind::NoEffect;
    std::string text;
    std::vector<std::string> lines;   // what the build gets, in the parser's wording
    double damageFactor = 1.0;        // "monsters take -30% additional damage": all your damage, minions' too
    double lifeFactor = 1.0;          // "+10% additional Max Life" of the monsters
    double extraLife = 0.0;           // what a Rare monster heals once or gets as Energy Shield, as a share of its Life
    // The ailments and Curses it puts on you, whose lines are in `lines`: netherrealmReport takes out those the build is
    // immune to, and all but the strongest of the same one from several lines.
    struct Ailment {
        std::vector<std::string> lines;
        std::vector<std::string> immunities;   // the stats that make a build immune to it
        std::string state;                     // what it leaves you ("Blinded"), for the lines that need it
        double strength = 0.0;                 // the same state from two lines: the stronger one counts
        std::vector<std::string> extra;        // "gains an additional effect: ...": counts beside a stronger one too
        bool curse = false;
        bool control = false;                  // a crowd control effect (tlidb: Frostbite, Weaken, Blinding, Paralysis, Slow)
    };
    std::vector<Ailment> ailments;
    std::string needs;                // counts only while another line keeps you so ("Upon being Blinded, ..."): an Ailment's state, or "Cursed"
    double controlReceived = 1.0;     // "+120% additional crowd control effects received": 2.2, for every one on you
    double perCurse = 0.0;            // "-17% additional damage for each Curse effect you have received"
    std::string damageKind;           // counts only on a build whose main skill deals this damage: "Attack" or "Spell"
    bool elites = false;              // counted, but only Rare (or Magic and Rare) monsters do it
    unsigned ranks = kEveryRank;      // the monsters a counted line is about
    // What it does to some of the monsters only, a rank's or an activity's: not in the map's own numbers (its kind is NotCounted),
    // but in the table by monster.
    struct Mobs {
        unsigned ranks = kEveryRank;
        std::string activity;         // as in netherrealm.json ("Vorax"); empty: whoever has the rank
        double damageFactor = 1.0;
        std::vector<std::string> lines;
    };
    std::optional<Mobs> mobs;
    std::string note;
};
MapLine readMapLine(const std::string& text);

struct MapSetup {
    int level = 0;                    // the monsters' level; 0 leaves the Config's
    std::vector<std::string> lines;   // every line of the map, its Compasses, its Probes and the Void Chart
    std::vector<std::string> activities;   // for the table by monster, as in netherrealm.json; the map's own monsters are always in it
};

struct MapSide {
    // Full DPS as the game lets it land (owner, 2026-12-25: always with the game's caps): 3T in every 6 frames for all
    // your skills together, damage worked out once a 1/30 s frame, at most 30 uses a second. The map's lines count before the cap.
    double dps = 0.0;
    double uncappedDps = 0.0;         // the same before the 3T cap (the build's own Config cap is left out)
    double cappedWindows = 0.0;       // share of the 6-frame windows that reach 3T
    Defences defences;
};

struct MapReport {
    MapSide town, map;                // the build as it is, and on the map
    double lifeFactor = 1.0;          // the monsters' Life against theirs without the lines
    // How many times as long the same monster takes to kill; infinity when the map leaves no damage, 0 without DPS in town.
    double killTime = 0.0;
    struct Row {
        MapLine line;                 // as it stands on this build: an immunity takes its lines away
        double damage = 0.0;          // DPS before the cap with this line alone / without it - 1
        bool other = false;           // it changes another defence the tab lists: Regain, Regeneration, a resistance ...
        double toughness = 0.0;       // the worst change of max hit or damage over time survived, the same way
    };
    std::vector<Row> rows;            // in the setup's order
    // DPS against each rank, Normal to Boss, of the map's own monsters (no activity) and then of each activity's (owner,
    // 2026-12-26). Their resistances and Armor are the Config's for every rank; Rare and Boss are Elites, Normal and Magic not.
    struct Mobs {
        std::string activity;
        std::array<double, 4> dps{}, uncapped{};
        std::array<double, 4> factor{1.0, 1.0, 1.0, 1.0};   // the activity's own lines alone
    };
    std::vector<Mobs> mobs;
};
MapReport netherrealmReport(const GameData& data, const nlohmann::json& build, const MapSetup& setup);

} // namespace tob
