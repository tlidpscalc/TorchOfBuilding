#pragma once

#include "tob/AreaMap.h"

#include "RangeMap.h"

#include <QPainterPath>
#include <QScrollArea>

#include <vector>

class QGridLayout;
class QLabel;
class QVBoxLayout;

// The areas of a build's skills round you, a gold disc in the middle, at one scale in metres, seen from above as the Config
// tab's Position map is, with the dummy where that map has it (owner, 2027-01-01). Each has its colour and its radius written on it; a dashed one is a reach (tob::AreaCircle::Kind).
class AreaDiagram : public QWidget {
    Q_OBJECT

public:
    explicit AreaDiagram(QWidget* parent = nullptr);
    // The biggest first; enemyMetres: how far to the right of you the dummy stands.
    void setCircles(std::vector<tob::AreaMap::Circle> circles, double enemyMetres);
    // One part's own map: its colour on the whole map, and the metres it must show so a skill's parts compare.
    void setPart(const tob::AreaMap::Circle& part, int colourIndex, double metresShown, double enemyMetres);
    QPainterPath outline(const tob::AreaCircle& c) const;   // on the widget: a circle, or a fan towards the dummy
    QPainterPath outline(const tob::AreaCircle& c, const tob::AreaCircle::Copy& copy) const;
    rangemap::Scale scale() const;
    static QColor colour(int index);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void drawCircles(QPainter& p) const;
    void drawCopies(QPainter& p, const tob::AreaCircle& c) const;   // on a part's own map: green hits the dummy, red misses it (owner, 2027-01-01)
    void drawRadii(QPainter& p) const;   // the metres on each circle, kept apart

    std::vector<tob::AreaMap::Circle> circles_;
    double enemyMetres_ = 4.0;
    int firstColour_ = 0;
    double metresShown_ = 0.0;
};

// The Sheet's Area tab (owner, 2026-12-29): the diagram, a row for each circle, and the skills whose radius is not known.
// It shows the radii the calculation worked out (tob::areaMap) and works out none itself.
class AreaPage : public QScrollArea {
    Q_OBJECT

public:
    explicit AreaPage(QWidget* parent = nullptr);
    // anySkill: the build has a main skill that could be worked out.
    void setMap(const tob::AreaMap& map, bool anySkill);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void restyle();
    void fillRows();
    void fillParts();    // a map of its own for each part of a skill that has several (owner, 2027-01-01)
    void placeParts();   // side by side where there is room

    tob::AreaMap map_;
    AreaDiagram* diagram_ = nullptr;
    QLabel* message_ = nullptr;   // in the diagram's place when there is nothing to draw
    QLabel* hint_ = nullptr;
    QWidget* parts_ = nullptr;
    QGridLayout* partsLayout_ = nullptr;
    QWidget* rows_ = nullptr;
    QVBoxLayout* rowsLayout_ = nullptr;
    QLabel* unknown_ = nullptr;
};
