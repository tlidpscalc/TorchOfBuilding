#pragma once

#include <QDialog>

#include <nlohmann/json.hpp>

#include <functional>
#include <string>
#include <vector>

#include "ModDps.h"

class QCheckBox;
class QComboBox;
class QSlider;
class QPlainTextEdit;
class RollEditor;

// The DPS of a prism (or Inverse Image) being crafted, for the value beside each of its mods (owner, 2026-12-10): the
// build with it on the talent tree, where one is installed. Empty functions: no values.
struct PrismDps {
    std::function<nlohmann::json(const nlohmann::json& prism)> with;   // window's thread
    std::function<double(const nlohmann::json& build)> dps;            // worker threads
};

// Crafts an Ethereal Prism (owner's rules): rarity (Rare/purple or Legendary), a base affix (core talent
// addition, replacement, or +75% to slot 2), slot 1 area, slot 2 "within the area" effect and, on Legendary
// prisms only, slot 3. Gives the prism object with the resolved lines the engine reads ("core_add",
// "core_replace", "slot2", "slot3", "amplify"); an installed prism keeps its "slot".
class PrismDialog : public QDialog {
    Q_OBJECT

public:
    PrismDialog(const nlohmann::json& prisms, const nlohmann::json& prism, QWidget* parent = nullptr);
    nlohmann::json prism() const;
    void setDps(PrismDps dps);
    ModDps* modDps() const { return modDps_; }   // null until setDps
    ModDpsValue shownDps(const QString& id) const;   // self-test: "base", "area", "slot2", "slot3", or "slot2 <entry's text>"

private:
    // What the boxes hold: prism() makes the prism of it, and the DPS values of one with a mod changed.
    struct Choice {
        std::string rarity;
        int base = -1;
        QString baseText;
        std::vector<double> baseValues;
        QString area;
        QString slot2;
        std::vector<double> slot2Values;
        QString slot3;
        std::vector<double> slot3Values;
        QStringList extra;
    };
    Choice choice() const;
    nlohmann::json prismOf(const Choice& c) const;
    QString baseLines(int base) const;   // a base affix's lines, " | " between
    ModDpsPass modDpsPass();
    ModDps* modDps_ = nullptr;
    PrismDps dps_;
    ModDpsLabel* areaDps_ = nullptr;
    void updateRolls();
    void fillBases();   // the base affixes this rarity can roll
    void fillSlot3();   // slot 3 effects, mutations only for the base's core talent

    const nlohmann::json& prisms_;
    nlohmann::json old_;
    QComboBox* rarity_;
    QComboBox* base_;
    RollEditor* baseRoll_;
    QComboBox* area_;
    QComboBox* slot2_;
    RollEditor* slot2Roll_;
    QComboBox* slot3_;
    RollEditor* slot3Roll_;
    QPlainTextEdit* extra_;
};

// The crafted prisms (the build's "prism_inventory") or Inverse Images ("inverse_inventory"), as cards in the
// game's style (prisms gold or purple, Inverse Images red): craft, edit or delete them, or pick one to install.
class PrismInventoryDialog : public QDialog {
    Q_OBJECT

public:
    PrismInventoryDialog(const nlohmann::json& prisms, nlohmann::json& inventory, bool inverse, const QString& installed,
                         bool canInstall, QWidget* parent = nullptr);
    void setDps(PrismDps dps) { dps_ = std::move(dps); }   // for the crafting windows it opens
    int chosen() const { return chosen_; }   // the prism to install, -1 for none

private:
    void showCards();

    const nlohmann::json& prisms_;
    nlohmann::json& inventory_;
    bool inverse_;
    bool canInstall_;
    int chosen_ = -1;
    PrismDps dps_;
    QWidget* cards_;
};

// A prism's affixes as the game lists them: its name, then "Effect Area", base and random affix lines.
QString prismName(const nlohmann::json& prism);
QStringList prismSummary(const nlohmann::json& prism);
QStringList inverseSummary(const nlohmann::json& inverse);

// An Inverse Image's fixed affixes: for Micro / Medium / Legendary Medium, whether that line is Tempered and its
// rolled effect on a slider (untempered: -100%, nothing). An installed one keeps its "slot".
class InverseDialog : public QDialog {
    Q_OBJECT

public:
    InverseDialog(const nlohmann::json& inverse, QWidget* parent = nullptr);
    nlohmann::json inverse() const;
    void setDps(PrismDps dps);
    ModDps* modDps() const { return modDps_; }

private:
    ModDps* modDps_ = nullptr;
    PrismDps dps_;
    ModDpsLabel* effectDps_[3];
    nlohmann::json old_;
    QCheckBox* tempered_[3];
    QSlider* effect_[3];
};
