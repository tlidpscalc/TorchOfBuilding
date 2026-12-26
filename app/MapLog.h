#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Netherrealm maps in the game's log (the owner's Singing Sand run, 2026-12-25). Entering an area writes:
//
//   [...]TLShipping: Display: [Game] LevelMgr@ LevelUid, LevelType, LevelId = 1091001 3 5001     (type 0: town)
//   [...]TLLua: Display: [Game] AttrUtils:SetSceneLv = 86
//   |         +2+value [1000]
//   |         | +KeyType [SpAreaId]          the plane: 1000 Glacial Abyss, 2000 Deep Space
//   |         +3+value [9]
//   |         | +KeyType [SpAreaLevel]       the Timemark, from 0 (netherrealm.json "timemarks")
//   [...]TLLua: Display: [Game] AffixInfos
//   +Id [5112005]                            one block a modifier (the tree dump before them stops at 30), and
//                                            another "[...]" line after each
//   +DangerNumbers                           "+DangerNumbers+1 [4301]" ... on one the game shows in amber or red
//   +Description [<p>-30</p>% additional Cold Damage for you]
//   [...]TLLua: Display: [Game] NetGameMgr:OnEnterAreaEnd()
//
// The fields of a block, and value and KeyType of a "+2", stand in another order each time the game is started (twenty logs
// another player shared with the owner, 2026-12-25), so they are paired once their block ends.
namespace gamelog {

struct MapEntry {
    bool town = false;        // left for town; the rest is then empty
    int plane = 0;            // SpAreaId, 0 when not written
    int timemark = -1;        // SpAreaLevel, -1 when not written
    int level = 0;            // the monsters' level
    struct Modifier {
        long long id = 0;
        std::string text;     // without its markup; empty or a key when the log has none
        int danger = 0;       // its colour in game: 1 amber (DangerNumbers 4302), 2 red (4301); the owner's screenshots, 2026-12-25
        // One of the game's Base Affix list: 5xxxxxx, or 35xxxxx on Profound maps (the Frosted one).
        // 3300000 is a game activity ("There are tarot cards that can be revealed in this stage"; owner, 2026-12-25).
        bool base() const { return id / 1000000 == 5 || id / 100000 == 35; }
    };
    std::vector<Modifier> modifiers;
};

// Reads the log line by line, whatever pieces it arrives in.
class MapReader {
public:
    // The area entered, once its last line is read.
    std::optional<MapEntry> feed(std::string_view line);
    void reset() { *this = {}; }

private:
    void endBlock();
    bool entering_ = false, modifiers_ = false;
    MapEntry entry_;
    std::optional<std::string> key_, value_;   // of the tree's list item being read
    MapEntry::Modifier modifier_;   // the block being read
    bool hasId_ = false, hasText_ = false;
};

// The Void Chart's active nodes in what the game writes at each login (the owner's logs, 2026-12-26; 23 logins on one chart add up
// to exactly its 92 Star Talents and 4 Prime ones):
//
//   |       +TalentTree+1+key [10626]
//   |       |          | +value [1]
//   |       |          +2+key [30004] ...
//   |       |          +31+...
//
// tlidb's node ids, Initial Nodes too, but only 30 of them, others each time: several logins are needed for a whole chart.
struct ChartLogin {
    std::string time;         // "2026.12.26-15.14.52", UTC
    std::vector<int> nodes;
    bool operator==(const ChartLogin&) const = default;
};

class ChartReader {
public:
    static constexpr std::string_view kList = "+TalentTree+1+";
    // The login's nodes, once the line after the last one is read.
    std::optional<ChartLogin> feed(std::string_view line);
    void reset() { *this = {}; }

private:
    ChartLogin login_;
    std::size_t column_ = 0;   // where the list's own "+" stands
    bool reading_ = false;
};

// Every login in a whole log, oldest first.
std::vector<ChartLogin> chartLogins(std::string_view log);

std::string withoutMarkup(std::string_view text);   // "<p>-30</p>% additional" -> "-30% additional"

}  // namespace gamelog
