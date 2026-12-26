#include "GameLogWatcher.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QThreadPool>

#include <algorithm>
#include <atomic>

struct GameLogWatcher::Search {
    std::vector<gamelog::ChartLogin> found;
    std::atomic<bool> done = false;   // set last: `found` is the watcher's from then on
};

GameLogWatcher::GameLogWatcher(std::function<QString()> path, bool watching, QObject* parent)
    : QObject(parent), path_(std::move(path)), watching_(false) {
    timer_.setInterval(1000);
    connect(&timer_, &QTimer::timeout, this, &GameLogWatcher::poll);
    setWatching(watching);
}

void GameLogWatcher::setWatching(bool on) {
    if (on == watching_) return;
    watching_ = on;
    file_.clear();
    pending_.clear();
    if (!on) return timer_.stop();
    timer_.start();
    poll();   // the log's end now: checks made before are not this session's
}

bool GameLogWatcher::readMaps(const QByteArray& added) {
    bool entered = false;
    mapLine_ += added;
    qsizetype from = 0;
    for (qsizetype end; (end = mapLine_.indexOf('\n', from)) >= 0; from = end + 1) {
        std::string_view line(mapLine_.constData() + from, static_cast<std::size_t>(end - from));
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (auto area = maps_.feed(line)) {
            entered = true;
            onMap_ = !area->town;
            if (onMap_) map_ = std::move(area);
        }
        if (auto login = charts_.feed(line)) logins_.push_back(std::move(*login));
    }
    mapLine_.remove(0, from);
    return entered;
}

// The logins before now: a chart needs several, and the game starts a new log each time it is run.
void GameLogWatcher::searchLogins() {
    constexpr int kSaved = 3;   // logs of earlier runs ("UE_game-backup-2026.12.26-11.34.52.log"), each up to a few hundred MB
    const QFileInfo log(file_);
    QStringList files{file_};
    for (const QString& name : log.dir().entryList({log.completeBaseName() + "-backup-*.log"}, QDir::Files, QDir::Name | QDir::Reversed).mid(0, kSaved))
        files << log.dir().filePath(name);
    search_ = std::make_shared<Search>();
    QThreadPool::globalInstance()->start([files, search = search_] {
        for (const QString& path : files) {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly) || file.size() == 0) continue;
            const qint64 size = file.size();
            constexpr qint64 kPart = 32LL << 20, kOverlap = 1LL << 20;   // read in parts: a mapped log could not be swapped by the game
            for (qint64 from = 0; from < size; from += kPart) {
                file.seek(from);
                const QByteArray part = file.read(kPart + kOverlap);
                for (auto& login : gamelog::chartLogins({part.constData(), static_cast<std::size_t>(part.size())})) search->found.push_back(std::move(login));
            }
        }
        search->done = true;
    });
}

void GameLogWatcher::takeLogins() {
    if (search_ && search_->done) {
        logins_.insert(logins_.end(), search_->found.begin(), search_->found.end());
        search_.reset();
    }
    if (logins_.empty()) return;
    emit loginsRead();
    logins_.clear();
}

void GameLogWatcher::poll() {
    if (!watching_) return;
    takeLogins();
    const QString path = path_ ? path_() : QString();
    if (path != file_) {   // a game folder set or changed: start at that log's end
        file_ = path;
        offset_ = -1;
        pending_.clear();
    }
    if (file_.isEmpty()) return;
    QFile file(file_);   // the game keeps the log open; reading alongside it is fine
    if (!file.open(QIODevice::ReadOnly)) return;
    const qint64 size = file.size();
    if (offset_ < 0) {
        offset_ = size;
        constexpr qint64 kLookBack = 8LL << 20;
        maps_.reset();
        mapLine_.clear();
        charts_.reset();
        searchLogins();
        if (file.seek(std::max<qint64>(0, size - kLookBack)) && readMaps(file.read(kLookBack))) emit areaEntered();
        return;
    }
    if (size < offset_) {   // the game started again and rewrote its log
        offset_ = 0;
        pending_.clear();
        maps_.reset();
        mapLine_.clear();
        charts_.reset();
    }
    if (size == offset_ || !file.seek(offset_)) return;
    // A burst of logging (a map loading) can be megabytes; a price check is a few kB, so only the last 4 MB of a big
    // step are kept.
    constexpr qint64 kMaxStep = 4LL << 20;
    const qint64 from = std::max(offset_, size - kMaxStep);
    if (from > offset_) {
        file.seek(from);
        pending_.clear();
        maps_.reset();
        mapLine_.clear();
        charts_.reset();
    }
    const QByteArray added = file.read(size - from);
    offset_ = from + added.size();
    const bool entered = readMaps(added);
    takeLogins();
    pending_.append(added.constData(), static_cast<std::size_t>(added.size()));

    // Complete searches are read; one still being written stays pending, with what follows it.
    static const std::string kSearch = "----Socket SendMessage STT----XchgSearchPrice";
    static const std::string kEnd = "----Socket SendMessage End----";
    std::size_t keep = pending_.rfind('\n');
    keep = keep == std::string::npos ? 0 : keep + 1;
    for (std::size_t at = pending_.find(kSearch); at != std::string::npos; at = pending_.find(kSearch, at + kSearch.size()))
        if (pending_.find(kEnd, at) == std::string::npos) {
            const std::size_t line = pending_.rfind('\n', at);
            keep = std::min(keep, line == std::string::npos ? 0 : line + 1);
            break;
        }
    for (const gamelog::PriceCheck& check : gamelog::priceChecks(pending_.substr(0, keep))) emit priceChecked(check);
    pending_.erase(0, keep);
    if (entered) emit areaEntered();
    if (pending_.size() > static_cast<std::size_t>(kMaxStep)) pending_.clear();   // a search that never ended
}
