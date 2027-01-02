#pragma once

#include "VersionChanges.h"
#include "tob/Versions.h"

#include <QDialog>
#include <QString>

#include <nlohmann/json.hpp>

#include <functional>
#include <map>
#include <optional>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;

// Build versions (owner, 2027-01-01; what a version is and how it is kept: tob/Versions.h): the two windows of the
// toolbar's Versions menu. They change nothing themselves; the window does (MainWindowVersions.cpp).

// Release version, and an older one's Edit: its name and what changed in it.
class VersionDialog : public QDialog {
    Q_OBJECT

public:
    // `about`: a line over the fields ("Level 97, Full DPS 3.92T").
    VersionDialog(const QString& title, const QString& about, const QString& name, const QString& note, const QString& accept, QWidget* parent);
    std::string name() const;
    std::string note() const;

private:
    QLineEdit* name_;
    QPlainTextEdit* note_;
};

// Version history: the build as it is now and every version, newest first; beside them what the picked one changed of
// another (the one before it, unless another is picked), with both worked out by this app.
class VersionHistory : public QDialog {
    Q_OBJECT

public:
    struct Window {
        std::function<const nlohmann::json&()> build, versions;   // the build as it is now, and its versions
        std::function<double(const nlohmann::json&)> dps;         // NaN when it cannot be worked out
        std::function<void(nlohmann::json&)> updateNames;         // an older version's names as they are now
        VersionChanges::Sources sources;                          // what shows the changes
        std::function<bool()> changed;                            // the build is not as its newest version
        std::function<void()> release;
        std::function<void(int)> view, restore;
        std::function<void(nlohmann::json)> setVersions;          // after an Edit or a Delete
        std::function<QString(const nlohmann::json&)> season;     // a snapshot's, empty when it is the one on screen
    };
    VersionHistory(Window window, QWidget* parent);

    void refresh();
    void compare(int version);   // what it changed of the one before; the first: what changed since
    void select(int version);          // kNow: the build as it is now
    static constexpr int kNow = -1;
    int selected() const;              // a version's index, or kNow
    void compareWith(int version);
    QTableWidget* table() const { return table_; }
    QString comparison() const;        // what the right side says, for the checks
    VersionChanges* changes() const { return changes_; }

private:
    void showSelected();
    void showComparison();
    void edit();
    void remove();
    std::optional<nlohmann::json> buildOf(int version) const;
    double dpsOf(const nlohmann::json& build);
    QString nameOf(int version) const;

    Window window_;
    QTableWidget* table_;
    QLabel* note_;
    QComboBox* against_;
    QLabel* dps_;
    VersionChanges* changes_;
    std::map<QString, QPushButton*> buttons_;
    std::map<std::size_t, double> known_;   // DPS by a build's text
};
