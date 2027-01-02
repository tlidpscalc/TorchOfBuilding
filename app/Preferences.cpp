#include "Preferences.h"

#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QEvent>
#include <QScreen>
#include <QSettings>
#include <QStandardPaths>
#include <QWidget>

#include <algorithm>
#include <clocale>
#include <iterator>

namespace prefs {

namespace {

int g_runningScale = 100;

constexpr const char* kScaleVariable = "QT_SCALE_FACTOR";
constexpr const char* kKeys[] = {"uiScale", "start/reopenLast", "builds/folder", "builds/backups", "autosaveSeconds", "watchGameLog", "keywordHint",
                                 "dummy", "language", "upgrades/light", "captureHovers", "pactLevel", "convertItems"};   // reset() removes them ("dummy" the whole group; "language": Lang.h)

int number(const char* key, int usual, int low, int high) {
    bool ok = false;
    const int v = QSettings().value(key, usual).toInt(&ok);
    return ok ? std::clamp(v, low, high) : usual;
}

// A window as it opens: no bigger than the screen has room for, and on it. Its title bar's height is not known yet.
class ScreenFit : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Show)
            if (auto* dialog = qobject_cast<QDialog*>(watched); dialog && dialog->isWindow() && dialog->screen()) {
                constexpr int kTitle = 36;
                const QRect room = dialog->screen()->availableGeometry().adjusted(0, kTitle, 0, -8);
                QRect at = dialog->geometry();
                at.setSize(at.size().boundedTo(room.size()));
                at.moveLeft(std::clamp(at.left(), room.left(), room.right() - at.width() + 1));
                at.moveTop(std::clamp(at.top(), room.top(), room.bottom() - at.height() + 1));
                if (at != dialog->geometry()) dialog->setGeometry(at);
            }
        return false;
    }
};

}  // namespace

QString dataFolder() {
    const QString dev = qEnvironmentVariable("TOB_SETTINGS_DIR");
    return dev.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) : dev;
}

int scale() {
    const int saved = QSettings().value(kKeys[0], 100).toInt();
    return std::find(std::begin(kScales), std::end(kScales), saved) != std::end(kScales) ? saved : 100;
}
void setScale(int percent) { QSettings().setValue(kKeys[0], percent); }
int runningScale() { return g_runningScale; }

void readDecimalPoints() { std::setlocale(LC_NUMERIC, "C"); }

void applyScale() {
    g_runningScale = scale();
    if (g_runningScale != 100)   // at 100% a QT_SCALE_FACTOR the player set for every Qt app stays
        qputenv(kScaleVariable, QByteArray::number(g_runningScale / 100.0));
}

void fitWindowsToScreen() {
    if (g_runningScale == 100) return;
    qunsetenv(kScaleVariable);   // read by now; a restart or an update started from here must read the setting itself
    if (g_runningScale > 100) qApp->installEventFilter(new ScreenFit(qApp));
}

void placeWindow(QWidget& window) {
    window.resize(1280, 800);   // the size Restore down gives the first time
    if (!window.restoreGeometry(QSettings().value("window/geometry").toByteArray()))
        window.setWindowState(window.windowState() | Qt::WindowMaximized);
}
void keepWindow(const QWidget& window) { QSettings().setValue("window/geometry", window.saveGeometry()); }

bool reopenLast() { return QSettings().value(kKeys[1], false).toBool(); }
void setReopenLast(bool on) { QSettings().setValue(kKeys[1], on); }

QString buildsFolder() { return QSettings().value(kKeys[2]).toString(); }
void setBuildsFolder(const QString& folder) {
    if (folder.isEmpty()) QSettings().remove(kKeys[2]);
    else QSettings().setValue(kKeys[2], folder);
}

int backups() { return number(kKeys[3], 10, 0, kMaxBackups); }
void setBackups(int count) { QSettings().setValue(kKeys[3], count); }

int autosaveSeconds() { return number(kKeys[4], 60, 5, 3600); }
void setAutosaveSeconds(int seconds) { QSettings().setValue(kKeys[4], seconds); }

bool watchGameLog() { return QSettings().value(kKeys[5], true).toBool(); }
void setWatchGameLog(bool on) { QSettings().setValue(kKeys[5], on); }

bool keywordHint() { return QSettings().value(kKeys[6], true).toBool(); }
void setKeywordHint(bool on) { QSettings().setValue(kKeys[6], on); }

int pactLevel() { return number("pactLevel", kMaxPactLevel, 1, kMaxPactLevel); }
void setPactLevel(int level) { QSettings().setValue("pactLevel", level); }

bool convertItems() { return QSettings().value("convertItems", true).toBool(); }
void setConvertItems(bool on) { QSettings().setValue("convertItems", on); }
bool captureHovers() { return QSettings().value("captureHovers", false).toBool(); }
void setCaptureHovers(bool on) { QSettings().setValue("captureHovers", on); }

bool lightUpgrades() { return QSettings().value("upgrades/light", true).toBool(); }
void setLightUpgrades(bool on) { QSettings().setValue("upgrades/light", on); }
int upgradeThreads(int processorThreads, bool light) {
    return light ? std::clamp(processorThreads / 4, 1, 8) : std::clamp(processorThreads * 3 / 4, 2, 16);
}

Dummy dummy() {
    const Dummy usual;
    Dummy d;
    d.seconds = number("dummy/seconds", usual.seconds, 1, 3600);
    d.instant = QSettings().value("dummy/instant", usual.instant).toBool();
    d.speed = number("dummy/speed", usual.speed, 1, 20);
    if (std::find(std::begin(kDummySpeeds), std::end(kDummySpeeds), d.speed) == std::end(kDummySpeeds)) d.speed = usual.speed;
    d.runs = number("dummy/runs", usual.runs, 1, 5000);
    d.cap = QSettings().value("dummy/cap", usual.cap).toBool();
    return d;
}

void setDummy(const Dummy& d) {
    QSettings settings;
    settings.setValue("dummy/seconds", d.seconds);
    settings.setValue("dummy/instant", d.instant);
    settings.setValue("dummy/speed", d.speed);
    settings.setValue("dummy/runs", d.runs);
    settings.setValue("dummy/cap", d.cap);
}

void reset() {
    QSettings settings;
    for (const char* key : kKeys) settings.remove(key);
}

}  // namespace prefs
