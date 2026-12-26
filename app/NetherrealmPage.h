#pragma once

#include "MapLog.h"

#include "tob/Netherrealm.h"
#include "tob/VoidChart.h"

#include <QWidget>

#include <nlohmann/json.hpp>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QFrame;
class QLabel;
class QPushButton;
class QTableWidget;
class QTimer;
class QVBoxLayout;
class AffixRow;
class MobTable;
class VoidChartWindow;
class SlotTile;

// Netherrealm tab (owner, 2026-12-25): the build in town against the build on a map, in DPS (always with the game's damage
// cap) and defences, for a Timemark, a map, its base affixes, Compasses and Probes. The map panel is laid out as the game's
// (owner's screenshot, the same day): the affixes in a list, the slots beside it; below it only what the map changes.
// "Follow my game" takes the map from the game's log as it is entered. The map is the app's, not the build's: it is kept
// in the settings, and the build is never changed. Worked out only while the tab is shown.
class NetherrealmPage : public QWidget {
    Q_OBJECT

public:
    // The game's slots from the top (owner, 2026-12-25): one Probe, the season's Compass (locked this season), four Compasses.
    static constexpr int kProbe = 0, kSeason = 1, kFirstCompass = 2, kSlots = 6;

    NetherrealmPage(const tob::GameData& data, const QString& dataDir, QWidget* parent = nullptr);
    void setBuild(const nlohmann::json& build);
    void mapEntered(const gamelog::MapEntry& map, bool still);   // from the game's log; `still`: not back in town yet
    void loginsRead(const std::vector<gamelog::ChartLogin>& logins);
    std::function<QString()> logState;   // why the log is not read; empty when it is

    void addAffix(const QString& text);
    void setSlot(int slot, const QString& name);   // empty: nothing in it; one the game does not take there changes nothing
    void calculate();
    void addActivity(const QString& activity);   // its key in netherrealm.json ("Vorax"), or "Tartarus"
    // The Void Chart (owner, 2026-12-26): set by hand in its window, or from the game's log with the map. It stays when the
    // map is cleared, as a character's does.
    VoidChartWindow* openChart();
    void setChart(const tob::VoidChart::Nodes& active);

    // For the window check.
    const tob::MapReport& report() const { return report_; }
    const nlohmann::json& maps() const { return maps_; }   // netherrealm.json
    QStringList knownAffixes() const;   // what Add affix offers, in English
    QStringList affixes() const;         // "text | effect", a "!" before an amber one, "!!" before a red one
    QStringList slotNames() const;       // the filled ones
    QStringList rows(bool all) const;    // the comparison, "name | town | map | change"; all: the unchanged ones too
    QString statusText() const;
    const tob::VoidChart& chart() const { return *chart_; }
    const tob::VoidChart::Nodes& chartNodes() const { return active_; }
    QStringList activityKeys() const;    // on the map, in the table's order
    MobTable* mobTable() const { return mobTable_; }

private:
    // What a map can have besides its own monsters: the line the game's log has when it is there (its Compass's first).
    struct Activity {
        std::string key, constellation, present;
    };
    struct Affix {
        QString text;
        int danger = 0;   // in game: 1 amber, 2 red
    };
    QWidget* mapPanel();
    void listActivities();
    QString activityName(const std::string& key) const;
    void pickActivity();
    void showMobs();
    void showChart();
    std::vector<std::string> chartLines() const;   // the active nodes' about a fight
    // Takes the Void Chart's lines out of what a map has besides its affixes.
    void readChart(std::vector<gamelog::MapEntry::Modifier>& others);
    void changed(bool byHand);   // the map changed: kept, and worked out again soon
    int level() const;
    const nlohmann::json* item(const QString& name) const;   // a Compass or Probe
    // Whether the game takes it in this slot, with the others as they are.
    bool fits(int slot, const nlohmann::json& item) const;
    QString probesHere() const;   // the Probes the Timemark takes: "Profound", "Deep Space", or none
    void fitProbe();              // locks or opens the Probe's slot, and takes out one that no longer fits
    std::vector<std::string> fightLines(const nlohmann::json& item) const;
    void pickItem(int slot);
    void pickAffix();
    void takeGameMap();
    void learn(const gamelog::MapEntry& map);
    void showMap();        // the affixes and slots, with their shares once worked out
    void showReport();
    void showStatus();
    void save() const;
    void restore();
    void restyle();

protected:
    void showEvent(QShowEvent* event) override;

private:
    const tob::GameData& data_;
    nlohmann::json maps_;            // netherrealm.json
    std::vector<Affix> known_;       // base affixes: the hand-kept ones, then those read from this PC's log
    nlohmann::json build_;
    std::vector<Affix> affixes_;
    std::array<QString, kSlots> slots_;
    std::unique_ptr<tob::VoidChart> chart_;
    tob::VoidChart::Nodes active_;
    VoidChartWindow* chartWindow_ = nullptr;
    std::vector<Activity> activities_;
    // What the game's log says is on the map; none once the map or chart is set by hand: then the chart's points and the
    // Compasses tell.
    std::optional<QStringList> logActivities_;
    QStringList added_;              // by hand
    std::optional<gamelog::MapEntry> game_;
    bool still_ = false;
    bool stale_ = true;
    bool filling_ = false;
    bool showAll_ = false;
    tob::MapReport report_;
    std::vector<int> slotRows_;      // the first of each slot's rows in report_, then the affixes' first
    QCheckBox* follow_;
    QLabel* status_;
    QComboBox* timemark_;
    QComboBox* map_;
    QLabel* level_;
    QFrame* panel_;
    QLabel* title_;
    QVBoxLayout* list_;
    QLabel* none_;
    std::vector<AffixRow*> affixRows_;
    std::array<SlotTile*, kSlots> tiles_;
    QPushButton* add_;
    QPushButton* chartButton_;
    MobTable* mobTable_;
    std::array<QLabel*, 3> headline_;
    QTableWidget* table_;
    QPushButton* all_;
    QLabel* note_;
    QTimer* timer_;
};
