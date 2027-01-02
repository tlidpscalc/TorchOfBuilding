#pragma once
// A build opens with the game data of its own season (owner, 2027-01-02): data/json is the current season's, and each older
// one kept has a copy as it last was in data/seasons/<season>/json ("SS14"; docs/build-format.md §3). Pictures and builds
// are in the data folder for all of them, and the engine's rules are the current ones for every build: no season is asked
// for in engine code. The app runs in one season at a time; a build of another restarts it there (MainWindowSeason.cpp).
//
// Here: which seasons there are, which one a build opens in, and what moving a build to another season does to it.
#include "NameIds.h"

#include <QString>

#include <nlohmann/json.hpp>

#include <string>
#include <utility>
#include <vector>

namespace seasondata {

inline constexpr const char* kFirst = "SS14";   // builds saved before they said their season (0.15.3) are all from it

// The build's "season", or kFirst.
std::string of(const nlohmann::json& build);
int number(const std::string& season);   // "SS14" -> 14; 0 when it is not one
// The newest season the text of a skills.json names ("SS14Season"); empty when none.
std::string newestIn(const QByteArray& skillsJson);

struct Seasons {
    QString root;                  // the data folder; empty when there is none
    std::string current;           // data/json's
    std::vector<std::string> old;  // those in data/seasons, newest first

    QString folder(const std::string& season) const;            // the folder whose "json" is the season's
    std::string openIn(const std::string& season) const;        // itself when kept, else the nearest newer one, else the current
};
// Walks up from the executable and the working directory to the data folder. Dev: TOB_DATA_DIR names it (the window check).
Seasons find();

// What moving a build to another season found.
struct Conversion {
    struct Talent {
        std::string board;      // its name
        int points = 0;
        std::string was, now;   // what the place gives; `now` empty: there is none, and the points were taken out
    };
    std::vector<std::pair<std::string, std::string>> renamed;   // old and new
    std::vector<std::pair<std::string, std::string>> gone;      // kind (NameIds.h) and name: no longer in the data
    std::vector<Talent> talents;
    bool empty() const { return renamed.empty() && gone.empty() && talents.empty(); }
};
// The build's names become the ones its ids have in `names` (the new season's). Points are kept by their place on the board,
// so a place that gives something else now is listed, and points with no place left are taken out. A talent whose numbers alone
// changed is not listed. The build's lines stay as they are. In every loadout.
Conversion convert(nlohmann::json& build, const nameids::Names& names, const nlohmann::json& oldBoards, const nlohmann::json& newBoards);

} // namespace seasondata
