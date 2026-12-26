#pragma once

#include "MapLog.h"
#include "PriceCheck.h"

#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Reads the game's log while the app is open (owner, 2026-12-06) for price checks: every second, what the game added
// since the last look. It starts at the log's end, so only checks made while the app runs count; a log the game
// rewrote (it does at each start) is read from its top. It also reads the areas entered (MapLog.h; owner, 2026-12-25), for
// the Netherrealm tab: with the log opened, its last few MB too, so a map entered before the app started is known. Nothing
// but the price checks, the last area and the logins' Void Chart nodes is kept. Those (owner, 2026-12-26) are looked for in the whole
// log and the ones the game saved before it, in a thread of its own.
class GameLogWatcher : public QObject {
    Q_OBJECT

public:
    // `path` gives the log's path now ("" while no game folder is set), asked at each look.
    explicit GameLogWatcher(std::function<QString()> path, bool watching = true, QObject* parent = nullptr);
    // Off, the log is not read at all; on again, it starts at the log's end as when the app opens.
    void setWatching(bool on);
    void poll();   // one look now (the timer's; the window check calls it too)
    // The Netherrealm map entered last, and whether the character is still there (false: back in town).
    const std::optional<gamelog::MapEntry>& map() const { return map_; }
    bool onMap() const { return onMap_; }
    const std::vector<gamelog::ChartLogin>& logins() const { return logins_; }   // found since the last loginsRead

signals:
    void priceChecked(const gamelog::PriceCheck& check);
    void areaEntered();   // map() or onMap() changed
    void loginsRead();    // logins()

private:
    bool readMaps(const QByteArray& added);   // true: an area was entered
    void searchLogins();
    void takeLogins();

    std::function<QString()> path_;
    bool watching_ = true;
    QString file_;          // the log being read
    qint64 offset_ = -1;    // bytes read so far (-1: not opened yet)
    std::string pending_;   // read but not yet complete (a line, or a search still being written)
    gamelog::MapReader maps_;
    QByteArray mapLine_;    // the last line, not yet whole
    std::optional<gamelog::MapEntry> map_;
    bool onMap_ = false;
    gamelog::ChartReader charts_;
    std::vector<gamelog::ChartLogin> logins_;
    struct Search;   // what the thread found; its own, so it may outlive the watcher
    std::shared_ptr<Search> search_;
    QTimer timer_;
};
