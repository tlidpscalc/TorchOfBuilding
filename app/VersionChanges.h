#pragma once

#include "GearView.h"
#include "tob/Versions.h"

#include <QWidget>

#include <nlohmann/json.hpp>

#include <functional>

struct CraftData;
class GearEditor;
class HeroEditor;
class SkillsEditor;
class SlateEditor;
class QVBoxLayout;

// The version history's right side (owner, 2027-01-01: pictures and hover cards instead of a wall of text): only what is not
// the same in two builds, a section for each part, each change as what was there -> what is there now. An item that is gone
// stands, faded, before an empty box. Pointing at a pair shows both cards side by side under banners (Before and After, or
// Removed or Added beside an Empty card: owner, 2027-01-01), the affixes they share greyed out.
class VersionChanges : public QWidget {
public:
    static QString arrowHtml();   // the arrow of a "was -> is" text, as large and bright as the drawn ones
    // The tabs that know how their things look; the builds compared are open in none of them.
    struct Sources {
        GearEditor* gear = nullptr;
        HeroEditor* hero = nullptr;
        SkillsEditor* skills = nullptr;
        SlateEditor* slates = nullptr;
        const CraftData* craft = nullptr;
        const nlohmann::json* skillData = nullptr;
        const nlohmann::json* boards = nullptr;
    };
    explicit VersionChanges(const Sources& sources, QWidget* parent = nullptr);

    void showChanges(const nlohmann::json& before, const nlohmann::json& after);
    void showNote(const QString& text);   // instead of changes
    QString described() const { return said_.join('\n'); }   // what it shows, as text, for the checks
    const std::vector<ItemCardPopup*>& cards() const { return cards_; }   // before's and after's

    using MakeCard = std::function<ItemCard()>;
    void showCards(QWidget* at, const MakeCard& before, const MakeCard& after);   // either may be empty
    void hideCards();

protected:
    void hideEvent(QHideEvent* e) override;

private:
    using Change = tob::VersionChange;
    QVBoxLayout* section(const QString& title);
    QWidget* pair(QWidget* before, QWidget* after, const QString& caption, MakeCard beforeCard = {}, MakeCard afterCard = {});
    QWidget* itemTile(const nlohmann::json* entry, const Change& change, const QString& slot);
    QWidget* round(const QPixmap& picture, int size, bool gold, const QString& name, std::function<void(QWidget*)> show = {}, QColor ring = {});
    QWidget* skillChip(const nlohmann::json* entry, const std::string& name, bool support, const CardBanner& banner);
    QWidget* skillPair(const nlohmann::json* before, const nlohmann::json* after, const std::string& was, const std::string& now, bool support);
    // A whole setup for another (a skill with its supports, a Pactspirit with its chain): side by side, an arrow between; null: nothing there.
    QWidget* swapped(QWidget* before, QWidget* after);
    QWidget* setup(QWidget* picture, const QString& name, const QString& note, const std::vector<QWidget*>& under);
    QWidget* skillSetup(const nlohmann::json* entry, const std::string& name, int level, const CardBanner& banner);
    QWidget* supportChange(const nlohmann::json* before, const nlohmann::json* after, const std::string& was, const std::string& now);
    QWidget* pactSetup(const nlohmann::json* pact, const nlohmann::json* other, const Change& change, bool after);
    QWidget* modPair(const Change& skill, const Change::Pick& pick);
    void say(const Change& change);

    void addItems(const std::vector<Change>& changes);      // gear
    void addHero(const std::vector<Change>& changes);
    void addSkills(const std::vector<Change>& changes, bool follower);
    void addSlates(const std::vector<Change>& changes);     // both boards, what differs outlined
    void addTalents(const std::vector<Change>& changes);
    QWidget* talentPage(const Change& change);
    void addPacts(const std::vector<Change>& changes);
    void addConfig(const std::vector<Change>& changes);
    void addBuild(const std::vector<Change>& changes);      // loadouts and notes
    MakeCard cardOf(const nlohmann::json* entry, const Change& change) const;
    const nlohmann::json* boardOf(const std::string& slug) const;

    Sources src_;
    nlohmann::json before_, after_;
    QWidget* content_ = nullptr;
    QVBoxLayout* column_ = nullptr;   // content_'s
    std::vector<ItemCardPopup*> cards_;
    nlohmann::json drawn_;            // the build slateDrawer_ has open
    SlateEditor* slateDrawer_ = nullptr;   // never shown: draws the boards of the builds compared
    QStringList said_;
};
