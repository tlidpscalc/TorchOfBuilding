#pragma once

#include <QDialog>
#include <QString>
#include <QWidget>

#include <nlohmann/json.hpp>

#include <cstddef>
#include <functional>
#include <future>
#include <map>
#include <optional>
#include <vector>

class LoadoutDialog;
class QComboBox;
class QPushButton;
class QTableWidget;
class QTimer;

// Build Loadouts (owner, 2026-11-22): the row above the results panel. Its drop-down lists the build's loadouts with
// their Full DPS and ends with "Edit Loadouts...", which opens the LoadoutDialog. The build file side (what a loadout
// keeps, switching without deleting anything) is tob/Loadouts.h.
//
// The versions released of the build (tob/Versions.h) are listed over the loadouts, oldest first, so that the list runs
// down to the build as it is now (owner, 2027-01-01: switching between them was hard to find). Picking one looks at it,
// read-only; the loadouts stay those of the player's own build, and picking one of them goes back to it.
//
// The bar never changes the build itself: a switch or an edit of the loadouts is handed to the window as the new
// build (changeRequested), which applies it as one Undo step and sets it back here (setBuild).
class LoadoutBar : public QWidget {
    Q_OBJECT

public:
    using Dps = std::function<double(const nlohmann::json&)>;
    explicit LoadoutBar(QWidget* parent = nullptr);
    ~LoadoutBar() override;

    void setDpsFunction(Dps dps) { dps_ = std::move(dps); }   // run on a worker thread
    // The build as it is now (after each change): the names refresh at once, the DPS shortly after.
    void setBuild(const nlohmann::json& build);
    const nlohmann::json& build() const { return build_; }
    // The build was edited and its DPS is not to be worked out (Auto-update DPS off): the names alone, until setBuild.
    void setStale();

    struct Version {
        QString name;
        std::optional<double> dps;   // as it was released
    };
    // `viewing`: the version on screen, -1 for none; `own`: the player's build, which waits meanwhile (null for none).
    // Before setBuild is given the version.
    void setVersions(std::vector<Version> versions, int viewing = -1, const nlohmann::json& own = {});
    void goTo(int index);   // loadout `index` of the player's build, also from a version

    QComboBox* picker() const { return picker_; }
    int count() const;
    int active() const;
    // Each loadout's Full DPS for the build last set; nullopt while it is worked out (or with no DPS function).
    std::vector<std::optional<double>> dps() const;
    void waitForDps();   // for the checks: until every DPS is in (runs the event loop)
    void waitForJob();   // the DPS job running, if any (the window, before it closes: the DPS function reads its data)

    // What the drop-down and the Edit Loadouts window ask for (each hands the new build to the window).
    void switchTo(int index);
    void cycle(int step);   // Ctrl+Tab / Ctrl+Shift+Tab
    void addNew(bool copy);
    void duplicate(int index);
    void rename(int index, const QString& name);
    void remove(int index);
    void move(int from, int to);

    LoadoutDialog* openEditor();   // Edit Loadouts (window-modal, does not block)

signals:
    // Before each switch or edit: the window hands its build as it is now (an edit still waiting for its pause) to
    // setBuild, so nothing typed is lost.
    void wantsBuild();
    void changeRequested(const nlohmann::json& build);
    void versionPicked(int index);
    void copyVersionAsked();      // the buttons under the drop-down while a version is on screen (owner, 2027-01-01)
    void saveVersionAsked();
    void compareVersionAsked();
    void ownPicked(int loadout);   // back from a version to that loadout of the player's build
    void refreshed();   // names or DPS changed (the Edit Loadouts window follows)

private:
    void fill();
    void startDps();
    void request(nlohmann::json build);
    const nlohmann::json& current();   // the build after wantsBuild

    Dps dps_;
    nlohmann::json build_;
    QComboBox* picker_ = nullptr;
    QTimer* timer_ = nullptr;
    LoadoutDialog* dialog_ = nullptr;
    std::map<std::size_t, double> cache_;   // DPS by a loadout's build text
    std::vector<std::size_t> keys_;         // each loadout's key for build_ (empty until worked out)
    std::map<std::string, double> lastByName_;   // shown until the new figures are in
    std::size_t buildKey_ = 0, jobKey_ = 0;
    std::vector<Version> versions_;
    int viewing_ = -1;
    QWidget* versionButtons_ = nullptr;
    nlohmann::json own_;                        // while a version is on screen (build_)
    std::map<std::string, double> ownByName_;   // own_'s DPS, as last shown
    std::future<void> job_;
    bool running_ = false;
};

// Edit Loadouts: each loadout with its Full DPS, the change against the active one and what it wears or picks unlike
// it; New (a copy of the active one, or empty), Duplicate, Rename (or double-click the name), Delete, Move Up / Down
// and Switch To.
class LoadoutDialog : public QDialog {
    Q_OBJECT

public:
    explicit LoadoutDialog(LoadoutBar* bar, QWidget* parent = nullptr);
    QTableWidget* table() const { return table_; }
    int selected() const;
    void refresh();

private:
    void act(const QString& what);

    LoadoutBar* bar_;
    QTableWidget* table_ = nullptr;
    std::map<QString, QPushButton*> buttons_;
    bool filling_ = false;
};
