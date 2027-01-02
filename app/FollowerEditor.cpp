#include "FollowerEditor.h"
#include "Keywords.h"
#include "Lang.h"
#include "ModDps.h"
#include "CheckColour.h"
#include "HoverStyle.h"
#include "CraftBoard.h"
#include "GameImages.h"
#include "GearView.h"
#include "SkillBoard.h"
#include "SkillCard.h"
#include "Theme.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QTabBar>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <map>
#include <functional>
#include <memory>

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

// A skill whose lines grant a stacking buff; the number of stacks to calculate with is set on that skill (owner).
bool grantsAmplification(const QStringList& lines) {
    return std::any_of(lines.begin(), lines.end(), [](const QString& l) { return l.contains("stack of Projectile Amplification"); });
}

const nlohmann::json* letterOf(const nlohmann::json& follower, const nlohmann::json& followers) {
    const auto l = follower.value("letter", nlohmann::json::object());
    if (!l.is_object() || l.empty()) return nullptr;
    for (const auto& f : followers["letters"])
        if (f.value("title", "") == l.value("title", "") && f.value("rarity", "") == l.value("rarity", "") &&
            f.value("slots", 0) == l.value("slots", 0))
            return &f;
    return nullptr;
}

const nlohmann::json* card(const nlohmann::json& skills, const std::string& name) {
    return !name.empty() && skills.contains(name) ? &skills[name] : nullptr;
}

bool isPlaceholder(const std::string& line) { return line.find("Support Skill") != std::string::npos && line[0] == '<'; }

// A Tartarus card's own lines (its first description block) and its number of support slots.
QStringList skillLines(const nlohmann::json& c) {
    QStringList out;
    const auto desc = c.value("description", nlohmann::json::array());
    if (!desc.empty())
        for (const auto& l : desc[0])
            if (!isPlaceholder(l.get<std::string>())) out << qs(l.get<std::string>());
    return out;
}

int supportSlots(const nlohmann::json& c) {
    int n = 0;
    for (const auto& block : c.value("description", nlohmann::json::array()))
        if (!block.empty() && isPlaceholder(block[0].get<std::string>())) ++n;
    return std::min(n, 2);   // a drop has at most 2 random supports; an equipped skill's 3rd mod is tempered (owner)
}

// A skill's mod pools (follower_mods.json, owner): "drop" holds the random supports a drop comes with, "temper"
// the mods an equipped skill can be tempered with (these never drop).
const nlohmann::json& pool(const nlohmann::json& followers, const std::string& skill, const char* which) {
    static const nlohmann::json empty = nlohmann::json::array();
    if (!followers["mods"].contains(skill) || !followers["mods"][skill].contains(which)) return empty;
    return followers["mods"][skill][which];
}

const nlohmann::json* poolMod(const nlohmann::json& followers, const std::string& skill, const std::string& mod, const char* which) {
    for (const auto& m : pool(followers, skill, which))
        if (m.value("name", "") == mod) return &m;
    return nullptr;
}

// Owner: lines that mention allies reach the player, and so do debuffs the follower puts on enemies.
bool reachesPlayer(const QString& line) {
    const QString l = line.toLower();
    static const QRegularExpression you("\\byou\\b");
    if (l.contains("allies") || l.contains("ally") || you.match(l).hasMatch()) return true;
    // A debuff on enemies, an Infiltration the follower inflicts (Blazing Meteor), or a buff it gives ("Spell Aggression
    // applied by the Follower").
    if (l.startsWith("gains a type of elemental resonance")) return false;   // the follower's own (resonatesFully)
    if (l.contains("infiltration") && l.contains("inflict")) return true;
    // Debuffs that name no enemy (owner, 2027-01-01): Forking Thunder's Mark, Leap Attack's Paralysis, resistance cuts "for the
    // target" (Weakened Elements, Deep Corrosion), Brand of Agony's curse on "units within the Safeguard Ring"; and how many
    // curses the follower can have on the enemy.
    if (l.contains("inflicts mark") || l.contains("inflicts paralysis") || l.contains("resistance for the target") || l.contains("are cursed by lv.") ||
        l.startsWith("followers can inflict"))
        return true;
    if (l.contains("applied by the follower")) return true;
    // The follower's own reaps (Reaping Agony) deal damage to the dummy (owner, 2026-12-05, issue #11).
    if (l.startsWith("reaps ") && l.contains("damage over time")) return true;
    // Focused Slash's Fortify is yours (tlidb /cn/: "the player gains"); "affects Followers as well" is the follower's.
    if (l.contains("fortify")) return !l.contains("affects followers");
    if (l.startsWith("inflicted wilt gains an additional effect")) return true;   // Bubo Plague: a debuff on the enemy
    // Armor cuts on "the target", and what a buff you have gains: Glacial Trajectory, Spell Overflow, more Stealth.
    if (l.contains("synergy shift") || l.contains("armor to the target") || l.contains("projectile amplification gains") || l.contains("max mystic spread") ||
        l.contains("max stealth stacks"))
        return true;
    // "taken by the target" (Pain Amplification, owner 2026-12-05) is a debuff on the enemy too.
    return (l.contains("enem") || l.contains("the target")) && (l.contains("taken") || l.contains("inflict") || l.contains("take "));
}

// A follower skill's seconds between uses: the card's Cooldown with its mods' "+X% (additional) Cooldown Recovery
// Speed for this skill" and "+Xs Cooldown for this skill" (0 = no cooldown).
double cooldownSeconds(const nlohmann::json& card, const QStringList& modLines) {
    static const QRegularExpression number("(\\d+(?:\\.\\d+)?)");
    double cooldown = number.match(qs(card.value("stats", nlohmann::json::object()).value("Cooldown", ""))).captured(1).toDouble();
    if (cooldown <= 0.0) return 0.0;
    static const QRegularExpression recoveryMod("([+-]\\d+(?:\\.\\d+)?)% (additional )?Cooldown Recovery Speed for this skill",
                                                QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression extraCooldown("([+-]\\d+(?:\\.\\d+)?) ?s Cooldown for this skill", QRegularExpression::CaseInsensitiveOption);
    double recInc = 0.0, recMore = 1.0;
    for (const QString& l : modLines) {
        if (const auto m = recoveryMod.match(l); m.hasMatch())
            m.captured(2).isEmpty() ? void(recInc += m.captured(1).toDouble()) : void(recMore *= 1.0 + m.captured(1).toDouble() / 100.0);
        if (const auto m = extraCooldown.match(l); m.hasMatch()) cooldown += m.captured(1).toDouble();
    }
    const double recovery = (1.0 + recInc / 100.0) * recMore;
    return cooldown > 0.0 && recovery > 0.0 ? cooldown / recovery : 0.0;
}

} // namespace

double FollowerEditor::skillUptime(const nlohmann::json& card, const QStringList& modLines) {
    const Timing t = skillTiming(card, modLines);
    return t.cooldown > 0.0 && t.duration > 0.0 ? std::clamp(t.duration / t.cooldown, 0.0, 1.0) : 1.0;
}

FollowerEditor::Timing FollowerEditor::skillTiming(const nlohmann::json& card, const QStringList& modLines) {
    double duration = 0.0;
    static const QRegularExpression lasts("\\b(?:lasts|for) (\\d+(?:\\.\\d+)?) ?s\\b", QRegularExpression::CaseInsensitiveOption);
    for (const QString& l : skillLines(card))
        if (const auto m = lasts.match(l); m.hasMatch()) {
            duration = m.captured(1).toDouble();
            break;
        }
    // A skill that lasts ("Lasts 4s") and buffs "for 4 s when this skill deals damage" keeps renewing the buff while it
    // deals damage, so the buff is up for the skill's duration plus its own (owner, 2026-11-01: Black Hole III, 4 s
    // every 6 s, is up all the time). ASSUMED: "Duration for this skill" lengthens the skill, not the buff.
    static const QRegularExpression skillLasts("\\blasts (\\d+(?:\\.\\d+)?) ?s\\b", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression onDamage("\\bfor (\\d+(?:\\.\\d+)?) ?s when this skill deals damage\\b",
                                             QRegularExpression::CaseInsensitiveOption);
    double lasting = 0.0, renewed = 0.0;
    for (const QString& l : skillLines(card)) {
        if (const auto m = skillLasts.match(l); m.hasMatch() && lasting == 0.0) lasting = m.captured(1).toDouble();
        if (const auto m = onDamage.match(l); m.hasMatch() && renewed == 0.0) renewed = m.captured(1).toDouble();
    }
    if (lasting > 0.0 && renewed > 0.0) duration = lasting;
    const double cycle = cooldownSeconds(card, modLines);
    if (cycle <= 0.0 || duration <= 0.0) return {};
    static const QRegularExpression durationMod("([+-]\\d+(?:\\.\\d+)?)% (additional )?Duration for this skill",
                                                QRegularExpression::CaseInsensitiveOption);
    double durInc = 0.0, durMore = 1.0;
    for (const QString& l : modLines)
        if (const auto m = durationMod.match(l); m.hasMatch())
            m.captured(2).isEmpty() ? void(durInc += m.captured(1).toDouble()) : void(durMore *= 1.0 + m.captured(1).toDouble() / 100.0);
    duration *= (1.0 + durInc / 100.0) * durMore;
    if (lasting > 0.0 && renewed > 0.0) duration += renewed;
    return {duration, cycle};
}

namespace {

bool hasTag(const nlohmann::json& card, const char* tag) {
    const auto tags = card.value("tags", nlohmann::json::array());
    return std::find(tags.begin(), tags.end(), tag) != tags.end();
}

// A Slash-Strike follower skill's Steep Strike chance: its lines' "+50% Steep Strike Chance for this skill".
double steepChance(const nlohmann::json& card, const QStringList& lines) {
    if (!hasTag(card, "Slash-Strike")) return 0.0;
    static const QRegularExpression chance(R"(^(?:[^:%]+ : )?(?:This skill )?\+?(\d+(?:\.\d+)?)% Steep Strike Chance(?: for this skill)?\.?$)",
                                           QRegularExpression::CaseInsensitiveOption);
    double pct = 0.0;
    for (const QString& l : lines)
        if (const auto m = chance.match(l.trimmed()); m.hasMatch()) pct += m.captured(1).toDouble();
    return std::clamp(pct / 100.0, 0.0, 1.0);
}

// Each follower skill's lines (its card's and its mods', "<skill> / <mod>" sources), in skill order.
std::vector<std::pair<QString, QStringList>> linesBySkill(const std::vector<FollowerEditor::Candidate>& candidates) {
    std::vector<std::pair<QString, QStringList>> out;
    for (const FollowerEditor::Candidate& c : candidates) {
        const QString skill = c.source.section(" / ", 0, 0);
        if (out.empty() || out.back().first != skill) out.push_back({skill, {}});
        out.back().second << c.text;
    }
    return out;
}

// A follower skill's speed from its own lines (owner, 2026-11-01: the 5 attacks / 3 casts a second are without
// supports): "+100% additional Attack and Cast Speed for this skill" (Instant Judgment) multiplies it. ASSUMED: a plain
// "+50% Attack and Cast Speed for this skill" multiplies it too (the base speed's own bonuses are not known).
double speedFactor(bool attack, const QStringList& lines) {
    static const QRegularExpression speed(R"(^\+?(\d+(?:\.\d+)?)% (additional )?(Attack and Cast|Attack|Cast) Speed for this skill$)",
                                          QRegularExpression::CaseInsensitiveOption);
    double factor = 1.0;
    for (const QString& l : lines)
        if (const auto m = speed.match(l.trimmed()); m.hasMatch()) {
            const QString kind = m.captured(3).toLower();
            if (kind == "attack and cast" || (kind == "attack") == attack) factor *= 1.0 + m.captured(1).toDouble() / 100.0;
        }
    return factor;
}

// Each follower skill's uses per second (owner, 2026-11-01): a skill with a cooldown is used as soon as it is off it,
// and the others take turns, one use each, in the time left. One use takes 1/5 s for an Attack, 1/3 s otherwise,
// shortened by the skill's own speed lines.
std::map<QString, double> useRates(const std::vector<std::pair<QString, QStringList>>& bySkill, const nlohmann::json& skills) {
    std::map<QString, double> out;
    double busy = 0.0, turn = 0.0;
    QStringList alternating;
    for (const auto& [skill, lines] : bySkill) {
        const nlohmann::json* c = card(skills, skill.toStdString());
        if (!c) continue;
        const bool attack = hasTag(*c, "Attack");
        const double useTime =
            1.0 / ((attack ? FollowerEditor::kAttacksPerSecond : FollowerEditor::kCastsPerSecond) * speedFactor(attack, lines));
        if (const double cd = cooldownSeconds(*c, lines); cd > 0.0) {
            out[skill] = 1.0 / std::max(cd, useTime);
            busy += out[skill] * useTime;
        } else {
            alternating << skill;
            turn += useTime;
        }
    }
    for (const QString& skill : alternating) out[skill] = std::max(0.0, 1.0 - busy) / turn;
    return out;
}

} // namespace

namespace {

// A stacking debuff a follower skill inflicts on enemies (Origin Tartarus: Shadow Dash III, "Inflicts 1 stack of debuff on
// enemies ... when casting this skill: +10% additional damage taken. Lasts 4s. Stacks up to 5 times."): the stacks
// refresh together on each cast (owner, 2026-12-05, tested in game), so a skill cast again before they run out holds the
// most; otherwise each cast's stacks, for its share of the time (the skill's uptime). Written as the engine reads it.
QString stackedDebuff(const QString& line, double cooldown) {
    static const QRegularExpression debuff(
        R"(^Inflicts (\d+) stacks? of debuff on enemies[^:]*: \+(\d+(?:\.\d+)?)% additional damage taken\. Lasts (\d+(?:\.\d+)?) ?s\. Stacks up to (\d+) times?\.?$)",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression deflection(R"(^Allies gain (\d+) stack\(s\) of Deflection when you cast this skill$)", QRegularExpression::CaseInsensitiveOption);
    if (const auto d = deflection.match(line.trimmed()); d.hasMatch() && cooldown > 0.0)   // Emergency Evasion: "you" is the follower
        return QString("Gains %1 stack(s) of Deflection every %2 s").arg(d.captured(1), QString::number(cooldown, 'g', 6));
    // Raging Warcry's debuff goes to the next 5 Attack hits of each cast, so the engine needs the time between casts.
    if (cooldown > 0.0 && line.trimmed().endsWith("Loses 1 stack of debuff when hit by an attack"))
        return QString("%1 every %2 s").arg(line.trimmed(), QString::number(cooldown, 'g', 6));
    const auto m = debuff.match(line.trimmed());
    if (!m.hasMatch()) return line;
    const double perCast = m.captured(1).toDouble(), value = m.captured(2).toDouble(), lasts = m.captured(3).toDouble();
    const double most = m.captured(4).toDouble();
    const double stacks = cooldown > 0.0 && cooldown < lasts ? most : std::min(perCast, most);
    return QString("Enemies take +%1% additional damage").arg(value * stacks);
}

// The same buff from more than one follower skill (Tactical Synergy on two of them) does not stack: it is written once,
// up while any of them has it. ASSUMED: at the largest of their uptimes (their cycles are not lined up).
std::vector<FollowerEditor::Candidate> mergeSameLines(const std::vector<FollowerEditor::Candidate>& chosen) {
    std::vector<FollowerEditor::Candidate> out;
    std::map<QString, std::size_t> at;
    for (const FollowerEditor::Candidate& c : chosen) {
        if (const auto it = at.find(c.text); it != at.end()) {
            if (c.uptime > out[it->second].uptime) out[it->second] = c;
            continue;
        }
        at[c.text] = out.size();
        out.push_back(c);
    }
    return out;
}

} // namespace

// Origin Split Firebolt's Elemental Infiltration needs all three Resonances: an Ignite, a Lightning Critical Strike and Cold
// Infiltration. It counts only when the follower's own skills have them all (owner, 2026-12-26). ASSUMED: any Lightning skill
// of its crits often enough.
static bool resonatesFully(const std::vector<FollowerEditor::Candidate>& lines, const nlohmann::json& skills) {
    static const QRegularExpression ignites(R"(\+100% Ignite Chance|(?<!when )\binflicts? (?:\d+ stack\(s\) of )?Ignite\b)", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression chills(R"(\binflicts Cold Infiltration\b)", QRegularExpression::CaseInsensitiveOption);
    bool ignite = false, cold = false, lightning = false;
    for (const FollowerEditor::Candidate& c : lines) {
        ignite = ignite || ignites.match(c.text).hasMatch();
        cold = cold || chills.match(c.text).hasMatch();
        const nlohmann::json* own = card(skills, c.source.section(" / ", 0, 0).toStdString());
        lightning = lightning || (own && hasTag(*own, "Lightning"));
    }
    return ignite && cold && lightning;
}

// Robin Hood Rampaging Rat's debuff "for 1s when a Projectile Skill lands a Critical Strike": the share of the time one of the
// follower's own Projectile Skills landed one in the last N s. A follower's skill crits 5% of the time (owner's follower sheet,
// 2026-12-26), or always with "guaranteed to land Critical Strikes". ASSUMED: one crit roll a use, whatever its Projectiles.
static double projectileCritUptime(double seconds, const std::vector<std::pair<QString, QStringList>>& bySkill,
                                   const std::map<QString, double>& rates, const nlohmann::json& skills) {
    constexpr double kFollowerCritChance = 0.05;
    double none = 1.0;
    for (const auto& [skill, lines] : bySkill) {
        const nlohmann::json* own = card(skills, skill.toStdString());
        if (!own || !rates.contains(skill) || !hasTag(*own, "Projectile")) continue;
        const bool always = std::any_of(lines.begin(), lines.end(), [](const QString& l) { return l.contains("guaranteed to land Critical Strikes"); });
        const double uses = rates.at(skill) * seconds;
        none *= always ? std::max(0.0, 1.0 - uses) : std::pow(1.0 - kFollowerCritChance, uses);
    }
    return 1.0 - none;
}

std::vector<FollowerEditor::Candidate> FollowerEditor::candidates(const nlohmann::json& f, const nlohmann::json& followers,
                                                                  const nlohmann::json& skills) {
    std::vector<Candidate> out;
    const nlohmann::json* letter = letterOf(f, followers);
    if (!letter) return out;
    const QString title = qs(letter->value("title", ""));
    for (const auto& l : (*letter)["lines"]) out.push_back({title, qs(l.get<std::string>()), reachesPlayer(qs(l.get<std::string>()))});
    nlohmann::json list = nlohmann::json::array();
    list.push_back(f.value("innate", nlohmann::json::object()));
    for (const auto& s : f.value("skills", nlohmann::json::array())) list.push_back(s);
    for (const auto& s : list) {
        if (!s.is_object()) continue;
        const nlohmann::json* c = card(skills, s.value("name", ""));
        if (!c) continue;
        const QString skill = qs(s.value("name", ""));
        const std::size_t first = out.size();
        // Under "Casts this skill to grant allies a defensive effect:" the lines up to "Lasts 4s" are yours too (Frost Shield, Life Tonic).
        bool forAllies = false;
        for (const QString& l : skillLines(*c)) {
            if (l.startsWith("Lasts ")) forAllies = false;
            out.push_back({skill, l, forAllies || reachesPlayer(l)});
            if (l.endsWith(":") && l.contains("allies")) forAllies = true;
        }
        nlohmann::json mods = s.value("supports", nlohmann::json::array());
        const bool hasTempered = !s.value("tempered", "").empty();
        if (hasTempered) mods.push_back(s.value("tempered", ""));
        QStringList modLines;
        for (std::size_t i = 0; i < mods.size(); ++i) {
            const std::string mod = mods[i].is_string() ? mods[i].get<std::string>() : "";
            const bool tempered = hasTempered && i + 1 == mods.size();
            if (const nlohmann::json* m = poolMod(followers, s.value("name", ""), mod, tempered ? "temper" : "drop"))
                for (const auto& l : (*m)["lines"]) {
                    modLines << qs(l.get<std::string>());
                    out.push_back({skill + " / " + qs(mod) + (tempered ? " (tempered)" : ""), qs(l.get<std::string>()),
                                   reachesPlayer(qs(l.get<std::string>()))});
                }
        }
        // The skill's lines and its mods' lines are up while its buff or debuff is.
        const Timing timing = skillTiming(*c, modLines);
        const double uptime = skillUptime(*c, modLines);
        const double cooldown = cooldownSeconds(*c, modLines);
        for (std::size_t i = first; i < out.size(); ++i) {
            if (const QString held = stackedDebuff(out[i].text, cooldown); held != out[i].text)
                out[i] = {out[i].source, held, reachesPlayer(held) || reachesPlayer(out[i].text)};
            if (out[i].text.startsWith("Gains ") && out[i].text.contains(" of Deflection every ")) continue;   // its uses are in the rate
            if (out[i].text.contains("Loses 1 stack of debuff when hit by an attack every ")) continue;   // the same
            if (out[i].text.contains("Synergy Shift")) continue;   // its stacks outlast the skill's cooldown (synergyShift)
            // ASSUMED: Adaptive Armor's bonuses always hold; unlike Potent Resistance, its text does not say "while this skill lasts".
            if (out[i].text.startsWith("For each ") && out[i].text.contains(" Skill, grants ")) continue;
            if (out[i].text.contains("if you are at Low Life. Interval")) continue;   // Life Tonic's heal, at once
            out[i].uptime = uptime;
            if (uptime < 1.0) out[i].duration = timing.duration, out[i].cooldown = timing.cooldown;
        }
    }
    if (const bool full = resonatesFully(out, skills); !full)
        for (Candidate& c : out)
            if (c.text.contains("inflicts Elemental Infiltration")) c.preset = false;
    // A buff "for N s when this skill launches a Steep Strike" is up while one came in the last N s:
    // 1 - (1 - chance)^(uses in N s), each use its own chance.
    const auto bySkill = linesBySkill(out);
    const auto rates = useRates(bySkill, skills);
    static const QRegularExpression onSteep(R"(for (\d+(?:\.\d+)?) ?s when (?:this skill launches a Steep Strike|a Steep Strike from this skill hits an enemy)$)",
                                            QRegularExpression::CaseInsensitiveOption);
    // Fortify comes with each of the skill's Steep Strikes, and goes with every skill the follower casts (owner, 2026-12-26):
    // the engine needs the time between them.
    static const QRegularExpression fortifyLost(R"(^You lose (\d+) stack\(s\) of Fortify when a skill is cast$)", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression onProjectileCrit(R"(for (\d+(?:\.\d+)?) ?s when a Projectile Skill lands a Critical Strike$)",
                                                     QRegularExpression::CaseInsensitiveOption);
    double followerCasts = 0.0;
    for (const auto& [skill, rate] : rates) followerCasts += rate;
    static const QRegularExpression fortify(R"(^(?:You gain|Gains) (\d+) stack\(s\) of Fortify .*Steep Strike)", QRegularExpression::CaseInsensitiveOption);
    for (Candidate& cand : out) {
        if (const auto crit = onProjectileCrit.match(cand.text); crit.hasMatch()) {
            cand.uptime = projectileCritUptime(crit.captured(1).toDouble(), bySkill, rates, skills);
            continue;
        }
        const auto m = onSteep.match(cand.text);
        const QString skill = cand.source.section(" / ", 0, 0);
        if (const auto lost = fortifyLost.match(cand.text); lost.hasMatch() && followerCasts > 0.0) {
            cand.text = QString("Loses %1 stack(s) of Fortify every %2 s").arg(lost.captured(1), QString::number(1.0 / followerCasts, 'g', 4));
            continue;
        }
        if (const auto gain = fortify.match(cand.text); gain.hasMatch() && rates.contains(skill)) {
            const auto own = std::find_if(bySkill.begin(), bySkill.end(), [&](const auto& s) { return s.first == skill; });
            const double steeps = rates.at(skill) * steepChance(*card(skills, skill.toStdString()), own->second);
            if (steeps > 0.0) cand.text = QString("Gains %1 stack(s) of Fortify every %2 s").arg(gain.captured(1), QString::number(1.0 / steeps, 'g', 4));
            continue;
        }
        const nlohmann::json* c = m.hasMatch() && rates.contains(skill) ? card(skills, skill.toStdString()) : nullptr;
        if (!c) continue;
        const auto lines = std::find_if(bySkill.begin(), bySkill.end(), [&](const auto& s) { return s.first == skill; })->second;
        cand.uptime = 1.0 - std::pow(1.0 - steepChance(*c, lines), rates.at(skill) * m.captured(1).toDouble());
        cand.duration = cand.cooldown = 0.0;   // by chance: averaged, not on a cycle
    }
    return out;
}

// Origin Black Hole's Synergy Shift comes from the follower's damage (owner, 2026-12-26): each stack lowers the Resistance of
// the element that put it on, so the stacks are shared out by element, by how often each of its skills is used. ASSUMED: a
// use counts the same whatever its hits; Physical damage puts on none. Empty when the follower deals no element.
static QString synergyShift(const std::vector<FollowerEditor::Candidate>& lines, const nlohmann::json& skills) {
    static const QRegularExpression deals(R"(\d+-\d+ (?:Attack|Spell|Hit|Persistent)? ?(Fire|Cold|Lightning|Erosion) Damage)",
                                          QRegularExpression::CaseInsensitiveOption);
    const auto bySkill = linesBySkill(lines);
    const auto rates = useRates(bySkill, skills);
    std::map<QString, double> uses;
    double all = 0.0;
    for (const auto& [skill, own] : bySkill) {
        if (!rates.contains(skill)) continue;
        for (const QString& l : own)
            if (const auto m = deals.match(l); m.hasMatch()) {
                uses[m.captured(1)] += rates.at(skill);
                all += rates.at(skill);
                break;
            }
    }
    QStringList shares;
    for (const auto& [element, rate] : uses)
        if (all > 0.0 && rate > 0.0) shares << QString("%1% %2").arg(QString::number(rate / all * 100.0, 'g', 6), element);
    return shares.isEmpty() ? QString() : "Synergy Shift from the follower's damage: " + shares.join(", ");
}

FollowerEditor::SlashCounts FollowerEditor::slashCounts(const nlohmann::json& f, const nlohmann::json& followers,
                                                        const nlohmann::json& skills) {
    SlashCounts out;
    const auto bySkill = linesBySkill(candidates(f, followers, skills));
    const auto rates = useRates(bySkill, skills);
    for (const auto& [skill, lines] : bySkill) {
        const nlohmann::json* c = card(skills, skill.toStdString());
        if (!c || !rates.contains(skill) || !hasTag(*c, "Slash-Strike")) continue;
        const double chance = steepChance(*c, lines);
        out.steepsRecently += rates.at(skill) * chance * 4.0;
        if (std::any_of(lines.begin(), lines.end(), [](const QString& l) { return l.contains("Sweep Slash launched by this skill recently"); }))
            out.sweepsRecently += rates.at(skill) * (1.0 - chance) * 4.0;
    }
    return out;
}

// The Wilt stacks the follower keeps on the enemy (Bubo Plague), from the hits a second of its skills that inflict it (owner,
// 2026-12-26), over Wilt's 1.5 s with its Duration lines, 30 at most (tlidb Wilt). ASSUMED: a use hits once, but for a skill that
// "strikes once every X s for Y s".
double FollowerEditor::wiltStacks(const nlohmann::json& f, const nlohmann::json& followers, const nlohmann::json& skills) {
    static const QRegularExpression chance(R"(^\+?(\d+(?:\.\d+)?)% Wilt Chance for this skill$)", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression inflicts(R"(^Inflicts (\d+) stack\(s\) of Wilt when this skill hits$)", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression strikes(R"(\bstrikes once every ([\d.]+) ?s for ([\d.]+) ?s)", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression lasts(R"(^([+-]\d+(?:\.\d+)?)% (additional )?Wilt Duration$)", QRegularExpression::CaseInsensitiveOption);
    const std::vector<Candidate> all = candidates(f, followers, skills);
    if (std::none_of(all.begin(), all.end(), [](const Candidate& c) { return c.text.startsWith("Inflicted Wilt gains"); })) return 0.0;   // nothing reads them
    const auto bySkill = linesBySkill(all);
    const auto rates = useRates(bySkill, skills);
    double perSecond = 0.0, increased = 0.0, more = 1.0;
    for (const auto& [skill, lines] : bySkill) {
        double wilts = 0.0, applied = 0.0, hits = 1.0;
        for (const QString& l : lines) {
            if (const auto m = chance.match(l); m.hasMatch()) wilts += m.captured(1).toDouble() / 100.0;
            if (const auto m = inflicts.match(l); m.hasMatch()) applied += m.captured(1).toDouble();
            if (const auto m = strikes.match(l); m.hasMatch()) hits = std::max(1.0, std::round(m.captured(2).toDouble() / m.captured(1).toDouble()));
            if (const auto m = lasts.match(l); m.hasMatch())
                m.captured(2).isEmpty() ? void(increased += m.captured(1).toDouble()) : void(more *= 1.0 + m.captured(1).toDouble() / 100.0);
        }
        if (rates.contains(skill)) perSecond += rates.at(skill) * hits * (std::min(1.0, wilts) + applied);
    }
    constexpr double kWiltSeconds = 1.5, kMostWilt = 30.0;
    return std::min(kMostWilt, perSecond * kWiltSeconds * (1.0 + increased / 100.0) * more);
}

// The Projectile Amplification stacks its Ice Shot holds up (owner, 2026-12-26): a stack for each Projectile fired in the last 4 s,
// 40 at most and more with "+10 Max Projectile Amplification Stacks". The Projectiles of a use are the card's, the letter's "+2
// Projectile Quantity" and the skill's own "+4 to Projectile Quantity for this skill" (a clip: 1 + 2, the count in steps of 3).
// ASSUMED: only the granting skill's own Projectiles count, at its use rate (useRates).
double FollowerEditor::amplificationStacks(const nlohmann::json& f, const nlohmann::json& followers, const nlohmann::json& skills) {
    static const QRegularExpression base(R"(^Fires (\d+) Projectiles? in its base state$)", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression more(R"(\+(\d+) (?:to )?Projectile Quantity(?: for this skill)?$)", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression cap(R"(\+(\d+) Max Projectile Amplification Stacks$)", QRegularExpression::CaseInsensitiveOption);
    const nlohmann::json* letter = letterOf(f, followers);
    if (!letter) return 0.0;
    double shared = 0.0;
    for (const auto& l : (*letter)["lines"])
        if (const auto m = more.match(qs(l.get<std::string>())); m.hasMatch()) shared += m.captured(1).toDouble();
    const auto bySkill = linesBySkill(candidates(f, followers, skills));
    const auto rates = useRates(bySkill, skills);
    constexpr double kLasts = 4.0;
    double stacks = 0.0, most = 40.0;
    for (const auto& [skill, lines] : bySkill) {
        if (!rates.contains(skill) || !grantsAmplification(lines)) continue;
        double projectiles = 1.0, own = 0.0;
        for (const QString& l : lines) {
            if (const auto m = base.match(l); m.hasMatch()) projectiles = m.captured(1).toDouble();
            if (const auto m = more.match(l); m.hasMatch()) own += m.captured(1).toDouble();
            if (const auto m = cap.match(l); m.hasMatch()) most += m.captured(1).toDouble();
        }
        stacks += rates.at(skill) * kLasts * (projectiles + shared + own);
    }
    return std::round(std::min(stacks, most));
}

// What the follower's letter, skills, supports and tempering make it do to enemies and allies (owner): an
// ailment it applies ("+100% Ignite Chance for this skill", "Inflicts Numbed when ...") and Projectile
// Amplification stacks. Each with the sources that give it.
FollowerEditor::Effects FollowerEditor::effects(const nlohmann::json& f, const nlohmann::json& followers,
                                                const nlohmann::json& skills) {
    Effects out;   // not "when inflicting Wilt", which asks for the ailment
    static const QRegularExpression chance("\\+100% (Ignite|Trauma|Wilt) Chance", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression inflicts("(?<!when )\\binflict(?:s|ing)? (?:\\d+ stack\\(s\\) of )?(Ignite|Trauma|Wilt|Numbed|Frostbite|Freeze)\\b",
                                             QRegularExpression::CaseInsensitiveOption);
    for (const Candidate& c : candidates(f, followers, skills)) {
        for (const QRegularExpression* re : {&chance, &inflicts}) {
            auto it = re->globalMatch(c.text);
            while (it.hasNext()) {
                QString name = it.next().captured(1).toLower();
                name[0] = name[0].toUpper();
                if (!out.ailments[name].contains(c.source)) out.ailments[name] << c.source;
            }
        }
    }
    // Projectile Amplification: its stacks are the Config's (owner, 2026-12-26); older files have them on the skill.
    nlohmann::json list = f.value("skills", nlohmann::json::array());
    list.insert(list.begin(), f.value("innate", nlohmann::json::object()));
    for (const auto& s : list) {
        const nlohmann::json* c = s.is_object() ? card(skills, s.value("name", "")) : nullptr;
        if (!c || !grantsAmplification(skillLines(*c))) continue;
        out.amplificationStacks = std::max(out.amplificationStacks, s.value("stacks", 0));
        out.amplificationSources << qs(s.value("name", ""));
    }
    return out;
}

// What the follower's Mystic Spread stacks come from (Buffs.cpp mysticSpread): the seconds between its Arcane Circles, the
// chance of a stack for each Spell Burst stack it consumes, and whether another of its skills can burst (tlidb's Spell
// Burst: none with a cooldown, no Sentry, Channeled or Combo Skill). Null without an Arcane Circle.
static nlohmann::json mysticSpread(const std::vector<FollowerEditor::Candidate>& lines, const nlohmann::json& skills) {
    static const QRegularExpression grants(R"(^Grants 1 stack of Mystic Spread to allies when casting this skill\..*?(\d+(?:\.\d+)?)% chance)",
                                           QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression more(R"(\+(\d+(?:\.\d+)?)% chance to gain 1 additional stack of Mystic Spread for each stack of Spell Burst consumed$)",
                                         QRegularExpression::CaseInsensitiveOption);
    double every = 0.0, chance = 0.0;
    bool circle = false, bursts = false;
    for (const auto& [skill, own] : linesBySkill(lines)) {
        const nlohmann::json* c = card(skills, skill.toStdString());
        if (!c) continue;
        const double cooldown = cooldownSeconds(*c, own);
        const bool barred = std::ranges::any_of(own, [](const QString& l) { return l.contains("cannot trigger Spell Burst"); });   // Burst Overload
        if (!barred && cooldown <= 0.0 && hasTag(*c, "Spell") && !hasTag(*c, "Sentry") && !hasTag(*c, "Channeled") && !hasTag(*c, "Combo")) bursts = true;
        for (const QString& l : own) {
            if (const auto m = grants.match(l); m.hasMatch()) circle = true, every = cooldown, chance += m.captured(1).toDouble() / 100.0;
            else if (const auto extra = more.match(l); extra.hasMatch()) chance += extra.captured(1).toDouble() / 100.0;
        }
    }
    if (!circle || every <= 0.0) return nullptr;
    return {{"every", every}, {"chance", std::min(chance, 1.0)}, {"bursts", bursts}};
}

void FollowerEditor::writeLines(nlohmann::json& build, const nlohmann::json& followers, const nlohmann::json& skills) {
    if (!build.contains("follower") || !build["follower"].is_object()) return;
    nlohmann::json& f = build["follower"];
    // With a letter, ailments and amplification come from the follower's mods; older files keep theirs.
    if (letterOf(f, followers)) {
        const Effects e = effects(f, followers, skills);
        nlohmann::json ailments = nlohmann::json::array();
        for (auto it = e.ailments.begin(); it != e.ailments.end(); ++it) ailments.push_back(it.key().toStdString());
        f["ailments"] = ailments;
        if (e.amplificationStacks > 0) f["projectile_amplification_stacks"] = e.amplificationStacks;
        else f.erase("projectile_amplification_stacks");
        if (const double held = e.amplificationStacks > 0 ? 0.0 : amplificationStacks(f, followers, skills); held > 0.0) f["amplification_held"] = held;
        else f.erase("amplification_held");
        // The follower's own Max Spell Burst (its letter, skills, supports and tempering: "+2 Max Spell Burst"), for the
        // Mystic Spread stacks its Arcane Circle grants. ASSUMED: every source counts for the follower as a whole.
        static const QRegularExpression maxBurst(R"(^\+(\d+) Max Spell Burst$)", QRegularExpression::CaseInsensitiveOption);
        int burst = 0;
        for (const Candidate& c : candidates(f, followers, skills))
            if (const auto m = maxBurst.match(c.text); m.hasMatch()) burst += m.captured(1).toInt();
        if (burst > 0) f["max_spell_burst"] = burst;
        else f.erase("max_spell_burst");
        if (nlohmann::json circle = mysticSpread(candidates(f, followers, skills), skills); circle.is_object()) f["mystic_spread"] = std::move(circle);
        else f.erase("mystic_spread");
        if (const double wilt = wiltStacks(f, followers, skills); wilt > 0.0) f["wilt_stacks"] = wilt;
        else f.erase("wilt_stacks");
        const SlashCounts slash = slashCounts(f, followers, skills);
        if (slash.steepsRecently > 0.0) f["steep_strikes_recently"] = slash.steepsRecently;
        else f.erase("steep_strikes_recently");
        if (slash.sweepsRecently > 0.0) f["sweep_slashes_recently"] = slash.sweepsRecently;
        else f.erase("sweep_slashes_recently");
    }
    nlohmann::json lines = nlohmann::json::array();
    const auto choices = f.value("line_choices", nlohmann::json::object());
    std::vector<Candidate> chosen;
    const std::vector<Candidate> every = candidates(f, followers, skills);
    for (const Candidate& c : every) {
        const std::string key = (c.source + "|" + c.text).toStdString();
        if (choices.contains(key) ? choices[key].get<bool>() : c.preset) chosen.push_back(c);
    }
    for (Candidate& c : chosen)
        if (c.text.contains("gains Synergy Shift", Qt::CaseInsensitive))
            if (const QString shift = synergyShift(every, skills); !shift.isEmpty()) c.text = shift;
    for (const Candidate& c : mergeSameLines(chosen)) {
        // A follower's reap is its own, not the player's: written "Follower reaps ..." for the engine.
        const std::string text = c.text.startsWith("Reaps ") ? "Follower reaps " + c.text.mid(6).toStdString() : c.text.toStdString();
        if (c.uptime >= 1.0) lines.push_back(text);
        else if (c.cooldown > 0.0)
            lines.push_back({{"text", text}, {"uptime", c.uptime}, {"skill", c.source.section(" / ", 0, 0).toStdString()},
                             {"duration", c.duration}, {"cooldown", c.cooldown}});
        else lines.push_back({{"text", text}, {"uptime", c.uptime}});
    }
    for (const auto& l : f.value("custom_lines", nlohmann::json::array())) lines.push_back(l);
    f["player_lines"] = lines;
}

QStringList FollowerEditor::problems(const nlohmann::json& build, const nlohmann::json& followers, const nlohmann::json& skills) {
    QStringList out;
    const auto f = build.value("follower", nlohmann::json::object());
    const nlohmann::json* letter = letterOf(f, followers);
    if (!letter) return out;
    const std::string type = letter->value("type", "");
    const auto equipped = f.value("skills", nlohmann::json::array());
    int count = 0;
    for (const auto& s : equipped) {
        if (!s.is_object() || s.value("name", "").empty()) continue;
        ++count;
        const nlohmann::json* c = card(skills, s.value("name", ""));
        const auto tags = c ? c->value("tags", nlohmann::json::array()) : nlohmann::json::array();
        if (std::find(tags.begin(), tags.end(), type) == tags.end())
            out << tr("%1 is not a %2 skill").arg(lang::skill(qs(s.value("name", ""))), lang::skill(qs(type)));
    }
    if (count > letter->value("slots", 0))
        out << tr("%1 skills equipped, the letter has %2 Active Skill Slot(s)").arg(count).arg(letter->value("slots", 0));
    return out;
}

namespace {

bool isTartarus(const std::string& n) { return n.rfind("Tartarus:", 0) == 0 || n.rfind("Origin Tartarus:", 0) == 0; }
bool isOrigin(const std::string& n) { return n.rfind("Origin Tartarus:", 0) == 0; }

// A skill hex's frame: red for an Origin Tartarus skill, gold for the others (owner's screenshots, 2026-10-31).
QColor hexColour(const std::string& n) { return isOrigin(n) ? QColor(176, 52, 46) : QColor(196, 132, 44); }

// Follower tile colours by rarity. ASSUMED (not seen in game yet): as the Gear tab's, Normal grey, Magic teal, Rare
// purple, Legendary orange, ULT red.
QString tileRarity(const std::string& r) {
    return r == "Magic" ? "magic" : r == "Rare" ? "rare" : r == "Legendary" ? "legendary" : r == "ULT" ? "vorax" : "base";
}

QString rarityName(const std::string& r) { return r == "ULT" ? FollowerEditor::tr("Ultimate") : FollowerEditor::tr(r.c_str()); }

// A named (ULT) letter's follower by its title, the others by type: "Witch Rat Follower".
QString letterName(const nlohmann::json& l) {
    return lang::name(l.value("rarity", "") == "ULT" ? qs(l.value("title", "")) : qs(l.value("type", "")) + " Follower");
}

QString slotsText(int count) {
    return count == 0 ? FollowerEditor::tr("no Skill Slot") : count == 1 ? FollowerEditor::tr("1 Skill Slot") : FollowerEditor::tr("%1 Skill Slots").arg(count);
}

// --- In the running language: the build, the candidates' keys and the pools keep the English names and lines. ---

// The words looked up by what the data holds: rarities, the Tartarus categories that are no tag, ailments.
[[maybe_unused]] constexpr const char* kShownWords[] = {
    QT_TRANSLATE_NOOP("FollowerEditor", "Normal"),    QT_TRANSLATE_NOOP("FollowerEditor", "Magic"),  QT_TRANSLATE_NOOP("FollowerEditor", "Rare"),
    QT_TRANSLATE_NOOP("FollowerEditor", "Legendary"), QT_TRANSLATE_NOOP("FollowerEditor", "All"),    QT_TRANSLATE_NOOP("FollowerEditor", "Origin"),
    QT_TRANSLATE_NOOP("FollowerEditor", "Ignite"),    QT_TRANSLATE_NOOP("FollowerEditor", "Trauma"), QT_TRANSLATE_NOOP("FollowerEditor", "Wilt"),
    QT_TRANSLATE_NOOP("FollowerEditor", "Numbed"),    QT_TRANSLATE_NOOP("FollowerEditor", "Frostbite"), QT_TRANSLATE_NOOP("FollowerEditor", "Freeze")};
QString wordShown(const QString& word) { return FollowerEditor::tr(word.toUtf8().constData()); }

QString categoryShown(const QString& category) { return category == "All" || category == "Origin" ? wordShown(category) : lang::skill(category); }

QStringList linesShown(QStringList lines) {
    for (QString& l : lines) l = lang::text(l);
    return lines;
}

// A candidate's line; five of them are the app's own words (stackedDebuff).
QString candidateShown(const QString& line) {
    static const QRegularExpression deflection(R"(^Gains (\d+) stack\(s\) of Deflection every (\S+) s$)"), taken(R"(^Enemies take \+(\S+)% additional damage$)");
    if (const auto m = deflection.match(line); m.hasMatch()) return FollowerEditor::tr("Gains %1 stack(s) of Deflection every %2 s").arg(m.captured(1), m.captured(2));
    static const QRegularExpression fortify(R"(^Gains (\d+) stack\(s\) of Fortify every (\S+) s$)");
    if (const auto m = fortify.match(line); m.hasMatch()) return FollowerEditor::tr("Gains %1 stack(s) of Fortify every %2 s").arg(m.captured(1), m.captured(2));
    static const QRegularExpression fortifyLost(R"(^Loses (\d+) stack\(s\) of Fortify every (\S+) s$)");
    if (const auto m = fortifyLost.match(line); m.hasMatch()) return FollowerEditor::tr("Loses %1 stack(s) of Fortify every %2 s").arg(m.captured(1), m.captured(2));
    if (const auto m = taken.match(line); m.hasMatch()) return FollowerEditor::tr("Enemies take +%1% additional damage").arg(m.captured(1));
    static const QRegularExpression timed(R"(^(.*Loses 1 stack of debuff when hit by an attack) every (\S+) s$)", QRegularExpression::DotMatchesEverythingOption);
    if (const auto m = timed.match(line); m.hasMatch()) return FollowerEditor::tr("%1 (every %2 s)").arg(lang::text(m.captured(1)), m.captured(2));
    return lang::text(line);
}

// "Tartarus: Black Hole III / Blind (tempered)", or the letter's title.
QString sourceShown(QString source) {
    static const QString kTempered = " (tempered)";
    const bool tempered = source.endsWith(kTempered);
    if (tempered) source.chop(kTempered.size());
    const qsizetype slash = source.indexOf(" / ");
    if (slash < 0) return isTartarus(source.toStdString()) ? lang::skill(source) : lang::name(source);
    const QString both = lang::skill(source.left(slash)) + " / " + lang::name(source.mid(slash + 3));
    return tempered ? FollowerEditor::tr("%1 (tempered)").arg(both) : both;
}

QString sourcesShown(QStringList sources) {
    for (QString& s : sources) s = sourceShown(s);
    return sources.join(", ").toHtmlEscaped();
}

// The Tartarus panel's categories: the game's first, then any other tag the skills have (not the follower types).
QStringList tartarusCategories(const nlohmann::json& skills) {
    QStringList out = {"All", "Origin", "Attack", "Spell", "Mobility", "Physical", "Cold", "Fire", "Lightning", "Erosion"};
    QStringList more;
    for (const auto& c : skills) {
        if (!isTartarus(c.value("name", ""))) continue;
        for (const auto& t : c.value("tags", nlohmann::json::array())) {
            const QString tag = qs(t.get<std::string>());
            if (!out.contains(tag) && !more.contains(tag) && tag != "Lone Wolf" && tag != "Mammoth" && tag != "Witch Rat" &&
                tag != "Lion Queen")
                more << tag;
        }
    }
    more.sort();
    return out + more;
}

void clearLayout(QLayout* layout, int keep = 0) {
    while (layout->count() > keep) {
        QLayoutItem* item = layout->takeAt(0);
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();   // one may be the button whose click led here
        }
        delete item;
    }
}

// The Tartarus panel's own sheets: the Follower page's colours in every theme, corners of the App style.
void styleTartarus(QFrame* panel, QListWidget* categories, QPushButton* remove) {
    theme::onChange(panel, [panel, categories, remove] {
        const int r = theme::radius(), rs = theme::radiusSmall();
        panel->setStyleSheet(
            QString("#tartarus { background: rgba(18, 18, 20, 235); border: 1px solid #4a4030; border-radius: %1px; }").arg(r));
        categories->setStyleSheet(QString("QListWidget { background: transparent; border: none; }"
                                          "QListWidget::item { padding: 7px; margin: 2px; border: 1px solid #3a3a3a; background: #26262a;"
                                          " color: #ddd; border-radius: %1px; }"
                                          "QListWidget::item:selected { background: #5a4a2a; color: white; border: 1px solid #c99a4a; }")
                                      .arg(rs));
        remove->setStyleSheet(
            QString("QPushButton { background: #d9a733; color: #1b1916; padding: 5px 22px; border-radius: %1px; }").arg(rs));
    });
}

QLabel* styled(const QString& text, const QString& style, double scale = 1.0) {
    auto* l = new keywords::Label(text);
    l->setStyleSheet(style);
    if (scale != 1.0) {
        QFont f = l->font();
        f.setPointSizeF(f.pointSizeF() * scale);
        l->setFont(f);
    }
    return l;
}

// A follower's or skill's name: no word of it is a keyword.
QLabel* named(const QString& text, const QString& style, double scale) {
    QLabel* l = styled(text, style, scale);
    static_cast<keywords::Label*>(l)->setName();
    return l;
}

} // namespace

// The Follower tab as the game's follower page (owner's screenshots, 2026-10-31): the follower's picture on the left;
// on the right "Follower" and its name, "Lv.89 | Legendary | Witch Rat", the letter's own affixes, the Initial Skill
// and the Skill Slots as hexes (hover: the skill's card). Change Follower picks the follower and its Initial Skill,
// which then stays (owner). A Skill Slot opens the Tartarus panel in the picture's place: categories, the skills as
// hexes (greyed with the reason), and the slot's supports and tempered mod. The affixes that reach you have their own
// window.
FollowerEditor::FollowerEditor(const nlohmann::json& followers, const nlohmann::json& skills, QWidget* parent)
    : QWidget(parent), followers_(followers), skills_(skills) {
    auto* outer = new QVBoxLayout(this);
    warnings_ = new QLabel;
    warnings_->setWordWrap(true);
    theme::onChange(warnings_, [w = warnings_] { w->setStyleSheet("color: " + theme::current().error.name()); });
    outer->addWidget(warnings_);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* content = new QWidget;
    page_ = content;
    content->setObjectName("followerPage");   // its colours follow the follower's rarity (see refresh)
    auto* columns = new QHBoxLayout(content);
    columns->setSpacing(18);
    scroll->setWidget(content);
    outer->addWidget(scroll, 1);

    // The Tartarus panel, in the picture's place while a slot is open.
    auto* panel = new QFrame;
    panel_ = panel;
    panel->setObjectName("tartarus");
    panel->setFixedWidth(540);
    auto* panelLayout = new QVBoxLayout(panel);
    auto* titleRow = new QHBoxLayout;
    panelTitle_ = named({}, "color: #ece5dc;", 1.3);
    titleRow->addWidget(panelTitle_, 1);
    auto* fromGame = new QPushButton(tr("Import from game..."));
    fromGame->setToolTip(tr("Equip a Tartarus skill you price-checked in game while the app is open, with its supports"));
    connect(fromGame, &QPushButton::clicked, this, &FollowerEditor::importFromGame);
    titleRow->addWidget(fromGame);
    auto* close = new QPushButton(QString::fromUtf8("✕"));
    close->setFixedSize(30, 30);
    close->setToolTip(tr("Close"));
    connect(close, &QPushButton::clicked, this, [this] { openSlot(-1); });
    titleRow->addWidget(close);
    panelLayout->addLayout(titleRow);
    gridArea_ = new QWidget;
    auto* gridColumn = new QVBoxLayout(gridArea_);
    gridColumn->setContentsMargins(0, 0, 0, 0);
    tartarusSearch_ = new QLineEdit;
    tartarusSearch_->setPlaceholderText(tr("Search Tartarus skills by name, tag or affix"));
    tartarusSearch_->setClearButtonEnabled(true);
    connect(tartarusSearch_, &QLineEdit::textChanged, this, [this] {
        if (!updating_) refreshPanel();
    });
    gridColumn->addWidget(tartarusSearch_);
    auto* gridRow = new QHBoxLayout;
    gridColumn->addLayout(gridRow, 1);
    categories_ = new QListWidget;
    categories_->setFixedWidth(116);
    for (const QString& category : tartarusCategories(skills_)) {
        categories_->addItem(categoryShown(category));
        categories_->item(categories_->count() - 1)->setData(Qt::UserRole, category);
    }
    if (!lang::english()) categories_->setFixedWidth(std::max(116, categories_->sizeHintForColumn(0) + 44));   // the words, their padding, the scroll bar
    categories_->setCurrentRow(0);
    connect(categories_, &QListWidget::currentItemChanged, this, [this](const QListWidgetItem* item) {
        if (updating_ || !item) return;
        category_ = item->data(Qt::UserRole).toString();
        refreshPanel();
    });
    gridRow->addWidget(categories_);
    auto* gridScroll = new QScrollArea;
    gridScroll->setWidgetResizable(true);
    gridScroll->setFrameShape(QFrame::NoFrame);
    gridScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    gridHolder_ = new QWidget;
    grid_ = new QGridLayout(gridHolder_);
    grid_->setSpacing(6);
    gridScroll->setWidget(gridHolder_);
    gridScroll->viewport()->setStyleSheet("background: transparent;");   // not the scrollbar
    gridScroll->setMinimumHeight(290);
    gridRow->addWidget(gridScroll, 1);
    panelLayout->addWidget(gridArea_, 1);
    panelNote_ = styled(QString::fromUtf8("⚠ ") + tr("Max 1 Origin Tartarus Skill"), "color: #ddd;");
    panelLayout->addWidget(panelNote_);
    remove_ = new QPushButton(tr("Remove"));
    styleTartarus(panel, categories_, remove_);
    connect(remove_, &QPushButton::clicked, this, [this] { QTimer::singleShot(0, this, [this] { equip({}); }); });
    auto* removeRow = new QHBoxLayout;
    ownDps_ = ModDps::ownBox();
    ownDps_->setStyleSheet("color: #ddd;");
    ownDps_->hide();   // until the page has a DPS function
    removeRow->addWidget(ownDps_);
    removeRow->addStretch(1);
    removeRow->addWidget(remove_);
    panelLayout->addLayout(removeRow);
    modTabs_ = new QTabBar;
    modTabs_->setExpanding(true);
    connect(modTabs_, &QTabBar::currentChanged, this, [this](int i) {
        if (updating_ || i < 0) return;
        modTab_ = modTabs_->tabData(i).toInt();
        refreshPanel();
    });
    panelLayout->addWidget(modTabs_);
    auto* modScroll = new QScrollArea;
    modScroll->setWidgetResizable(true);
    modScroll->setFrameShape(QFrame::NoFrame);
    modScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* modHolder = new QWidget;
    modRows_ = new QVBoxLayout(modHolder);
    modRows_->setSpacing(6);
    modRows_->setContentsMargins(0, 0, 6, 0);
    modRows_->addStretch();
    modScroll->setWidget(modHolder);
    modScroll->viewport()->setStyleSheet("background: transparent;");   // not the scrollbar
    modScroll->setMinimumHeight(220);
    panelLayout->addWidget(modScroll, 1);
    panel->hide();
    columns->addWidget(panel);

    portrait_ = new QLabel;
    portrait_->setFixedSize(300, 340);
    portrait_->setAlignment(Qt::AlignCenter);
    columns->addWidget(portrait_, 0, Qt::AlignTop);

    // The follower's page.
    auto* info = new QVBoxLayout;
    // Change Follower above the name, big enough to find (owner, 2026-10-31).
    auto* change = new QPushButton(tr("Change Follower"));
    stylePrimaryButton(change);
    connect(change, &QPushButton::clicked, this, &FollowerEditor::changeFollower);
    auto* fromGameRow = new QHBoxLayout;
    fromGameRow->addWidget(change);
    auto* followerFromGame = new QPushButton(tr("Import from game..."));
    followerFromGame->setToolTip(tr("A follower (or Tartarus skill) you price-checked in game while the app is open"));
    connect(followerFromGame, &QPushButton::clicked, this, &FollowerEditor::importFromGame);
    fromGameRow->addWidget(followerFromGame);
    fromGameRow->addStretch();
    info->addLayout(fromGameRow);
    info->addSpacing(8);
    auto* plate = new QFrame;
    plate_ = plate;
    plate->setObjectName("plate");
    auto* plateLayout = new QVBoxLayout(plate);
    plateLayout->setSpacing(0);
    plateLayout->addWidget(styled(tr("Follower"), "color: #cfc6b8; background: transparent;", 1.4));
    name_ = named({}, {}, 1.6);
    plateLayout->addWidget(name_);
    info->addWidget(plate);
    // Rarity and type; no level, which changes nothing here (owner, 2026-10-31).
    info_ = styled({}, "color: #ece5dc;", 1.15);
    info->addWidget(info_);
    letterLines_ = styled({}, "color: #a39a8c;", 1.1);
    letterLines_->setWordWrap(true);
    info->addWidget(letterLines_);
    info->addSpacing(24);
    auto* skillRow = new QHBoxLayout;
    skillRow->setSpacing(26);
    const QString headStyle = "color: #f2efe9; padding: 2px 8px; background: qlineargradient(x1:0, y1:0, x2:1, y2:0, "
                              "stop:0 rgba(170, 130, 60, 200), stop:1 rgba(170, 130, 60, 0));";
    for (int k = 0; k < kSkills; ++k) {
        hex_[k] = new HexButton(78, true);
        hex_[k]->setOnDark(true);
        hex_[k]->setCheckable(true);
        hex_[k]->setProperty("slot", k);
        hex_[k]->installEventFilter(this);
        connect(hex_[k], &HexButton::clicked, this, [this, k] { openSlot(slot_ == k ? -1 : k); });
    }
    auto* initialColumn = new QVBoxLayout;
    initialHead_ = styled(tr("Initial Skill"), headStyle, 1.1);
    initialColumn->addWidget(initialHead_, 0, Qt::AlignLeft);
    initialColumn->addWidget(hex_[0], 0, Qt::AlignLeft);
    skillRow->addLayout(initialColumn);
    auto* slotColumn = new QVBoxLayout;
    slotHead_ = styled(tr("Skill Slot"), headStyle, 1.1);
    slotColumn->addWidget(slotHead_, 0, Qt::AlignLeft);
    auto* slotHexes = new QHBoxLayout;
    slotHexes->setSpacing(16);
    slotHexes->addWidget(hex_[1]);
    slotHexes->addWidget(hex_[2]);
    slotHexes->addStretch();
    slotColumn->addLayout(slotHexes);
    skillRow->addLayout(slotColumn);
    skillRow->addStretch();
    info->addLayout(skillRow);
    info->addSpacing(16);
    reachButton_ = new QPushButton;
    connect(reachButton_, &QPushButton::clicked, this, [this] {
        reachDialog_->show();
        reachDialog_->raise();
    });
    info->addWidget(reachButton_, 0, Qt::AlignLeft);
    effects_ = new QLabel;
    effects_->setWordWrap(true);
    effects_->setTextFormat(Qt::RichText);
    effects_->setStyleSheet("color: #cfc6b8;");
    info->addWidget(effects_);
    info->addStretch(1);
    columns->addLayout(info, 1);

    // The hover card.
    auto* cardFrame = new QFrame(this, Qt::ToolTip | Qt::FramelessWindowHint);
    card_ = cardFrame;
    cardFrame->setObjectName("followerCard");
    roundHoverCard(cardFrame);
    keywords::holdable(cardFrame);
    cardFrame->setFixedWidth(360);
    new QVBoxLayout(cardFrame);
    cardFrame->hide();

    // Affixes that reach you, in their own window.
    reachDialog_ = new QDialog(this);
    reachDialog_->setWindowTitle(tr("Affixes that reach you"));
    reachDialog_->resize(760, 640);
    auto* reach = new QVBoxLayout(reachDialog_);
    reach->addWidget(new QLabel(tr("<b>Affixes that reach you</b> (ticked: mentions allies or debuffs enemies)")));
    lines_ = new QListWidget;
    lines_->setWordWrap(true);
    reach->addWidget(lines_, 2);
    connect(lines_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        if (updating_ || !build_) return;
        follower()["line_choices"][item->data(Qt::UserRole).toString().toStdString()] = item->checkState() == Qt::Checked;
        apply();
    });
    reach->addWidget(new QLabel(tr("Extra affixes on you, one per row, as shown in game")));
    custom_ = new QPlainTextEdit;
    reach->addWidget(custom_, 1);
    connect(custom_, &QPlainTextEdit::textChanged, this, [this] {
        if (updating_ || !build_) return;
        nlohmann::json custom = nlohmann::json::array();
        for (const QString& l : custom_->toPlainText().split('\n'))
            if (!l.trimmed().isEmpty()) custom.push_back(l.trimmed().toStdString());
        follower()["custom_lines"] = custom;
        apply();
    });
}

nlohmann::json& FollowerEditor::follower() { return (*build_)["follower"]; }

nlohmann::json FollowerEditor::skillAt(int slot) const {
    if (!build_ || !build_->contains("follower")) return nlohmann::json::object();
    const nlohmann::json& f = (*build_)["follower"];
    if (slot == 0) return f.value("innate", nlohmann::json::object());
    const auto list = f.value("skills", nlohmann::json::array());
    return slot - 1 < static_cast<int>(list.size()) && list[slot - 1].is_object() ? list[slot - 1] : nlohmann::json::object();
}

void FollowerEditor::setSkillAt(int slot, const nlohmann::json& entry) {
    nlohmann::json& f = follower();
    if (slot == 0) {
        f["innate"] = entry;
        return;
    }
    if (!f.contains("skills") || !f["skills"].is_array()) f["skills"] = nlohmann::json::array();
    while (static_cast<int>(f["skills"].size()) < slot) f["skills"].push_back({{"name", ""}});
    f["skills"][slot - 1] = entry;
}

void FollowerEditor::setBuild(nlohmann::json* build, bool keepView) {
    build_ = build;
    if (!build_) return;
    nlohmann::json& f = follower();
    if (!f.is_object()) f = nlohmann::json::object();
    // Older build files: the follower's player_lines are kept as written.
    if (!f.contains("letter") && !f.contains("custom_lines")) f["custom_lines"] = f.value("player_lines", nlohmann::json::array());
    if (!keepView) slot_ = -1;
    finish();
    refresh();
}

void FollowerEditor::refresh() {
    if (!build_) return;
    const bool wasUpdating = updating_;
    updating_ = true;
    const nlohmann::json& f = follower();
    const nlohmann::json* letter = letterOf(f, followers_);
    const std::string type = letter ? letter->value("type", "") : "";
    const int slotCount = letter ? letter->value("slots", 0) : 0;

    const QPixmap face = letter ? followerImage(type) : QPixmap();
    if (face.isNull()) portrait_->setText(letter ? lang::skill(qs(type)) : tr("No follower"));
    else portrait_->setPixmap(face.scaled(portrait_->size() - QSize(20, 20), Qt::KeepAspectRatio, Qt::SmoothTransformation));
    name_->setText(letter ? letterName(*letter) : tr("No follower"));
    // The page in the follower's rarity colour (owner, 2026-10-31), as its tile: Normal grey, Magic teal, Rare purple,
    // Legendary gold, Ultimate red. Gold without a follower.
    struct Theme {
        const char *accent, *glow, *top, *bottom, *name;
    };
    const std::string rarity = letter ? letter->value("rarity", "") : "Legendary";
    const Theme theme = rarity == "Normal"  ? Theme{"#9a9a9a", "140, 140, 140", "#1a1a1a", "#2c2c2c", "#e2e2e2"}
                        : rarity == "Magic" ? Theme{"#3fb0c0", "47, 143, 156", "#111b1d", "#163a40", "#9fe4ee"}
                        : rarity == "Rare"  ? Theme{"#a07ad8", "122, 85, 180", "#17131e", "#2e2244", "#cdb6f4"}
                        : rarity == "ULT"   ? Theme{"#d0504a", "168, 48, 42", "#1c1313", "#3c1714", "#ff9a86"}
                                            : Theme{"#c99a4a", "150, 110, 50", "#1b1916", "#2e2414", "#f0d9a8"};
    page_->setStyleSheet(QString("#followerPage { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %1, stop:1 %2); }")
                             .arg(theme.top, theme.bottom));
    plate_->setStyleSheet(QString("#plate { border-left: 3px solid %1; background: qlineargradient(x1:0, y1:0, x2:1, y2:0, "
                                  "stop:0 rgba(%2, 150), stop:1 rgba(%2, 0)); }")
                              .arg(theme.accent, theme.glow));
    portrait_->setStyleSheet(QString("QLabel { color: #a39a8c; border: 1px solid %1; background: qradialgradient(cx:0.5, cy:0.45, "
                                     "radius:0.75, fx:0.5, fy:0.45, stop:0 rgba(%2, 200), stop:1 %3); }")
                                 .arg(theme.accent, theme.glow, theme.top));
    name_->setStyleSheet(QString("color: %1; background: transparent;").arg(theme.name));
    info_->setText(letter ? QString("%1  |  %2").arg(rarityName(letter->value("rarity", "")), lang::skill(qs(type)))
                          : tr("Custom affixes only: see Affixes that reach you"));
    QStringList letterText;
    if (letter)
        for (const auto& l : (*letter)["lines"]) letterText << qs(l.get<std::string>());
    letterLines_->setText(linesShown(letterText).join("\n"));
    letterLines_->setVisible(!letterText.isEmpty());
    initialHead_->setVisible(letter != nullptr);
    slotHead_->setVisible(letter && slotCount > 0);
    for (int k = 0; k < kSkills; ++k) {
        const bool open = letter && (k == 0 || k <= slotCount);
        hex_[k]->setVisible(open);
        const std::string name = skillAt(k).value("name", "");
        hex_[k]->setSkill(qs(name), hexColour(name), followerSkillImage(name));
        if (!name.empty()) hex_[k]->setShown(lang::skill(qs(name)));
        hex_[k]->setChecked(k == slot_);
    }

    lines_->clear();
    const auto choices = f.value("line_choices", nlohmann::json::object());
    int ticked = 0, total = 0;
    for (const Candidate& c : candidates(f, followers_, skills_)) {
        const QString key = c.source + "|" + c.text;
        const QString up = c.uptime < 1.0 ? "   " + tr("(up %1% of the time)").arg(std::round(c.uptime * 1000.0) / 10.0) : QString();
        auto* item = new QListWidgetItem(QString("%1   [%2]%3").arg(candidateShown(c.text), sourceShown(c.source), up));
        item->setData(Qt::UserRole, key);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        const bool on = choices.contains(key.toStdString()) ? choices[key.toStdString()].get<bool>() : c.preset;
        item->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        lines_->addItem(item);
        ticked += on;
        ++total;
    }
    QStringList custom;
    for (const auto& l : f.value("custom_lines", nlohmann::json::array())) custom << qs(l.get<std::string>());
    if (custom_->toPlainText() != custom.join('\n')) custom_->setPlainText(custom.join('\n'));
    reachButton_->setText(tr("Affixes that reach you (%1 of %2 ticked%3)...")
                              .arg(ticked)
                              .arg(total)
                              .arg(custom.isEmpty() ? QString() : tr(", %1 extra").arg(custom.size())));
    QStringList shown;
    if (letter) {
        const Effects e = effects(f, followers_, skills_);
        for (auto it = e.ailments.begin(); it != e.ailments.end(); ++it)
            shown << QString("<b>%1</b>: %2").arg(wordShown(it.key()), sourcesShown(it.value()));
        if (!e.amplificationSources.isEmpty() && e.amplificationStacks == 0)
            shown << tr("<b>Projectile Amplification</b>: %1 (%2 stacks at its use rate; the Config tab can set them)")
                         .arg(sourcesShown(e.amplificationSources))
                         .arg(amplificationStacks(f, followers_, skills_));
        else if (!e.amplificationSources.isEmpty())
            shown << tr("<b>Projectile Amplification</b>: %1 (set its stacks on the Config tab)").arg(sourcesShown(e.amplificationSources));
    } else {
        // An older build file's follower: what it was saved with.
        for (const auto& a : f.value("ailments", nlohmann::json::array())) shown << tr("<b>%1</b>: as saved").arg(wordShown(qs(a.get<std::string>())));
        if (f.contains("projectile_amplification_stacks"))
            shown << tr("<b>Projectile Amplification</b>: as saved");
    }
    effects_->setText("<b>" + tr("On enemies and allies") + "</b><br>" + (shown.isEmpty() ? tr("No ailments or Projectile Amplification.")
                                                                            : shown.join("<br>")));
    refreshPanel();
    updating_ = wasUpdating;
}

// Whether a skill is one of this follower's type.
bool FollowerEditor::ofType(const nlohmann::json& c) const {
    const nlohmann::json* letter = build_ ? letterOf((*build_)["follower"], followers_) : nullptr;
    return letter && hasTag(c, letter->value("type", "").c_str());
}

// Why the open slot cannot take this skill: another type's, already equipped, or a second Origin Tartarus skill.
QString FollowerEditor::whyNot(int slot, const nlohmann::json& c) const {
    const nlohmann::json* letter = build_ ? letterOf((*build_)["follower"], followers_) : nullptr;
    if (!letter) return tr("No follower");
    if (!ofType(c)) return tr("Not a %1 skill").arg(lang::skill(qs(letter->value("type", ""))));
    const std::string name = c.value("name", "");
    for (int k = 0; k < kSkills; ++k)
        if (k != slot && skillAt(k).value("name", "") == name) return tr("Already equipped");
    if (isOrigin(name))
        for (int k = 1; k < kSkills; ++k)
            if (k != slot && isOrigin(skillAt(k).value("name", ""))) return tr("Max 1 Origin Tartarus Skill");
    return {};
}

std::vector<FollowerEditor::Choice> FollowerEditor::tartarusChoices() const {
    std::vector<Choice> out;
    if (slot_ <= 0) return out;
    for (const auto& c : skills_) {
        const std::string name = c.value("name", "");
        if (!isTartarus(name)) continue;
        const auto tags = c.value("tags", nlohmann::json::array());
        if (category_ == "Origin" ? !isOrigin(name)
                                  : category_ != "All" && std::find(tags.begin(), tags.end(), category_.toStdString()) == tags.end())
            continue;
        // The search: the skill's name, tags or affixes.
        if (const QString needle = tartarusSearch_->text().trimmed(); !needle.isEmpty()) {
            QStringList text = skillLines(c);
            text << qs(name);
            for (const auto& t : tags) text << qs(t.get<std::string>());
            QString all = text.join(' ');
            if (!lang::english()) {   // either language finds it
                all += ' ' + lang::skill(qs(name)) + ' ' + linesShown(skillLines(c)).join(' ');
                for (const auto& t : tags) all += ' ' + lang::skill(qs(t.get<std::string>()));
            }
            if (!all.contains(needle, Qt::CaseInsensitive)) continue;
        }
        out.push_back({qs(name), whyNot(slot_, c), ofType(c)});
    }
    // The ones this follower can take first, Origin Tartarus skills leading, as the game's grid.
    std::stable_sort(out.begin(), out.end(), [](const Choice& a, const Choice& b) {
        if (a.fits != b.fits) return a.fits;
        const bool oa = a.name.startsWith("Origin"), ob = b.name.startsWith("Origin");
        if (oa != ob) return oa;
        return a.name < b.name;
    });
    return out;
}

void FollowerEditor::refreshPanel() {
    const nlohmann::json* letter = build_ ? letterOf(follower(), followers_) : nullptr;
    const bool open = letter && slot_ >= 0 && hex_[slot_]->isVisibleTo(this);
    panel_->setVisible(open);
    portrait_->setVisible(!open);
    if (!open) return;
    const bool wasUpdating = updating_;
    updating_ = true;
    const nlohmann::json entry = skillAt(slot_);
    const std::string name = entry.value("name", "");
    const nlohmann::json* c = card(skills_, name);
    panelTitle_->setText(slot_ == 0 ? tr("Initial Skill: %1").arg(lang::skill(qs(name))) : tr("Tartarus"));
    gridArea_->setVisible(slot_ > 0);
    panelNote_->setVisible(slot_ > 0);
    remove_->setVisible(slot_ > 0 && !name.empty());

    // The skills as hexes. The Initial Skill stays (owner): its panel shows only its supports.
    clearLayout(grid_);
    if (slot_ > 0) {
        for (int k = 0; k < categories_->count(); ++k)
            if (categories_->item(k)->data(Qt::UserRole) == category_) categories_->setCurrentRow(k);
        int i = 0;
        for (const Choice& choice : tartarusChoices()) {
            const std::string skill = choice.name.toStdString();
            auto* hex = new HexButton(60, false);
            hex->setSkill(choice.name, hexColour(skill), followerSkillImage(skill));
            hex->setShown(lang::skill(choice.name));
            hex->setFixedSize(hex->sizeHint());
            hex->setCheckable(true);
            hex->setChecked(skill == name);
            hex->setProperty("skill", choice.name);
            hex->installEventFilter(this);
            if (!choice.why.isEmpty() && skill != name) {
                auto* fade = new QGraphicsOpacityEffect(hex);
                fade->setOpacity(0.35);
                hex->setGraphicsEffect(fade);
            }
            const QString why = choice.why;
            connect(hex, &HexButton::clicked, this, [this, hex, skill, why] {
                if (why.isEmpty()) QTimer::singleShot(0, this, [this, skill] { equip(qs(skill)); });
                else hex->setChecked(false);
            });
            grid_->addWidget(hex, i / 5, i % 5);
            ++i;
        }
        // Spare room below and to the right, so the hexes keep their size at the top left.
        for (int r = 0; r <= i / 5 + 1; ++r) grid_->setRowStretch(r, r == i / 5 + 1 ? 1 : 0);
        grid_->setColumnStretch(5, 1);
        const QSize cell = HexButton(60, false).sizeHint() + QSize(grid_->spacing(), grid_->spacing());
        gridHolder_->setMinimumSize(cell.width() * 5, cell.height() * ((i + 4) / 5) + 12);
    }

    // The slot's supports (drops, T1) and, for a Skill Slot, its tempered mod (T0; owner's screenshots).
    const int supportCount = c ? supportSlots(*c) : 0;
    std::vector<std::pair<QString, int>> tabs;
    for (int s = 0; s < supportCount; ++s) tabs.emplace_back(tr("Support %1").arg(s + 1), s);
    if (c && slot_ > 0) tabs.emplace_back(tr("Tempered"), 2);
    bool same = modTabs_->count() == static_cast<int>(tabs.size());
    for (int i = 0; same && i < modTabs_->count(); ++i) same = modTabs_->tabText(i).startsWith(tabs[i].first);   // after it, its mod's DPS
    if (!same) {
        while (modTabs_->count() > 0) modTabs_->removeTab(0);
        for (const auto& [label, which] : tabs) modTabs_->setTabData(modTabs_->addTab(label), which);
    }
    int tab = 0;
    for (int i = 0; i < modTabs_->count(); ++i)
        if (modTabs_->tabData(i).toInt() == modTab_) tab = i;
    if (modTabs_->count() > 0) {
        modTabs_->setCurrentIndex(tab);
        modTab_ = modTabs_->tabData(tab).toInt();
    }
    modTabs_->setVisible(!tabs.empty());
    modPicks_.clear();
    clearLayout(modRows_, 1);
    if (!tabs.empty()) {
        const int which = modTab_;
        const auto supports = entry.value("supports", nlohmann::json::array());
        auto supportAt = [&](int i) {
            return i < static_cast<int>(supports.size()) && supports[i].is_string() ? supports[i].get<std::string>() : std::string();
        };
        const std::string current = which == 2 ? entry.value("tempered", "") : supportAt(which);
        const std::string other = which < 2 ? supportAt(1 - which) : std::string();
        auto addRow = [this](const QString& text, const QString& tier, const QColor& colour, bool enabled, const QString& why,
                             bool selected, const std::string& mod, std::function<void()> pick) {
            auto* row = new PickRow;
            if (enabled) modPicks_.emplace_back(qs(mod), row);
            row->setContent(text, tier, colour, enabled, why);
            row->setSelected(selected);
            connect(row, &PickRow::clicked, this, [this, pick] { QTimer::singleShot(0, this, pick); });
            modRows_->insertWidget(modRows_->count() - 1, row);
        };
        addRow(which == 2 ? tr("(Not tempered)") : tr("(No support)"), {}, {}, true, {}, current.empty(), {},
               [this, which] { pickMod(which, {}); });
        for (const auto& m : pool(followers_, name, which == 2 ? "temper" : "drop")) {
            const std::string mod = m.value("name", "");
            QStringList text = {lang::name(qs(mod))};
            for (const auto& l : m["lines"]) text << lang::text(qs(l.get<std::string>()));
            const bool taken = which < 2 && mod == other && mod != current;
            addRow(text.join("\n"), which == 2 ? "T0" : "T1", tierColor(which == 2 ? 0 : 1), !taken,
                   taken ? tr("Already on this skill") : QString(), mod == current, mod,
                   [this, which, mod] { pickMod(which, qs(mod)); });
        }
    }
    updating_ = wasUpdating;
    if (modDps_) modDps_->refresh();
}

void FollowerEditor::setDpsFunction(std::function<double(const nlohmann::json&)> dps) {
    if (!modDps_) modDps_ = new ModDps(this);
    modDps_->setFunctions(std::move(dps), [this] { return modDpsPass(); });
    ownDps_->show();
}

// The build may have changed on another tab.
void FollowerEditor::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (modDps_) modDps_->refresh();
}

nlohmann::json FollowerEditor::withMod(int which, const std::string& mod) const {
    nlohmann::json copy = *build_;
    nlohmann::json entry = skillAt(slot_);
    putMod(entry, which, mod);
    nlohmann::json& f = copy["follower"];
    if (slot_ == 0) f["innate"] = entry;
    else f["skills"][static_cast<std::size_t>(slot_ - 1)] = entry;
    writeLines(copy, followers_, skills_);
    return copy;
}

ModDpsPass FollowerEditor::modDpsPass() {
    ModDpsPass pass;
    if (!build_ || slot_ < 0 || !panel_->isVisible()) return pass;
    const nlohmann::json entry = skillAt(slot_);
    pass.key = std::to_string(std::hash<std::string>{}(build_->dump()));
    pass.build = [this] { return *build_; };
    const std::string at = pass.key + "|" + std::to_string(slot_) + "|";
    const auto held = [&](int which) {
        if (which == 2) return entry.value("tempered", "");
        const auto supports = entry.value("supports", nlohmann::json::array());
        return which < static_cast<int>(supports.size()) && supports[which].is_string() ? supports[which].get<std::string>() : std::string();
    };
    const auto ask = [&](const QString& id, int which, const std::string& mod, bool own) {
        ModDpsAsk a;
        a.id = id;
        a.own = own;
        a.key = mod == held(which) ? pass.key : at + std::to_string(which) + "|" + mod;
        a.build = [this, which, mod] { return withMod(which, mod); };
        return a;
    };
    for (int i = 0; i < modTabs_->count(); ++i) {
        const int which = modTabs_->tabData(i).toInt();
        const QString name = modTabs_->tabText(i).section("  ", 0, 0);   // "Support 1  +1.10%"
        if (held(which).empty()) {
            modTabs_->setTabText(i, name);
            modTabs_->setTabToolTip(i, {});
            continue;
        }
        ModDpsAsk a = ask(QString("slot %1 tab %2").arg(slot_).arg(which), which, {}, true);
        a.show = [this, name, i](const ModDpsValue& v) {
            modTabs_->setTabText(i, v.hidden ? name : name + "  " + v.percent());
            modTabs_->setTabToolTip(i, v.tip(true));
        };
        a.onScreen = ModDps::onScreen(modTabs_);
        pass.asks.push_back(std::move(a));
    }
    for (const auto& [mod, row] : modPicks_) {
        ModDpsAsk a = ask(QString("slot %1 pick %2 %3").arg(slot_).arg(modTab_).arg(mod), modTab_, mod.toStdString(), false);
        a.show = [row = QPointer<PickRow>(row)](const ModDpsValue& v) {
            if (row) row->setDps(v);
        };
        a.onScreen = ModDps::onScreen(row);
        pass.asks.push_back(std::move(a));
    }
    return pass;
}

ModDpsValue FollowerEditor::modDpsShown(const QString& mod) const {
    return modDps_->last(QString("slot %1 pick %2 %3").arg(slot_).arg(modTab_).arg(mod));
}

ModDpsValue FollowerEditor::tabDpsShown(int which) const { return modDps_->last(QString("slot %1 tab %2").arg(slot_).arg(which)); }

void FollowerEditor::apply() {
    if (!build_) return;
    finish();
    refresh();
    emit changed();
}

void FollowerEditor::finish() {
    writeLines(*build_, followers_, skills_);
    const QStringList issues = problems(*build_, followers_, skills_);
    warnings_->setText(issues.join("\n"));
    warnings_->setVisible(!issues.isEmpty());
}

QStringList FollowerEditor::slotSkills() const {
    QStringList out;
    for (int k = 0; k < kSkills; ++k)
        if (hex_[k]->isVisibleTo(this)) out << qs(skillAt(k).value("name", ""));
    return out;
}

void FollowerEditor::openSlot(int slot) {
    slot_ = slot >= 0 && slot < kSkills && hex_[slot]->isVisibleTo(this) ? slot : -1;
    modTab_ = 0;
    card_->hide();
    refresh();
}

void FollowerEditor::searchTartarus(const QString& text) { tartarusSearch_->setText(text); }

void FollowerEditor::setCategory(const QString& category) {
    category_ = category;
    refreshPanel();
}

// Equips the skill in the open Skill Slot ("" empties it). A different skill comes with its own supports.
void FollowerEditor::equip(const QString& skill) {
    if (!build_ || slot_ <= 0) return;
    if (qs(skillAt(slot_).value("name", "")) == skill) return;
    setSkillAt(slot_, skill.isEmpty() ? nlohmann::json{{"name", ""}}
                                      : nlohmann::json{{"name", skill.toStdString()}, {"supports", nlohmann::json::array()}});
    modTab_ = 0;
    apply();
}

void FollowerEditor::putMod(nlohmann::json& e, int which, const std::string& mod) const {
    if (which == 2) {
        if (mod.empty()) e.erase("tempered");
        else e["tempered"] = mod;
    } else {
        nlohmann::json sups = e.value("supports", nlohmann::json::array());
        while (static_cast<int>(sups.size()) <= which) sups.push_back("");
        sups[which] = mod;
        e["supports"] = sups;
    }
}

void FollowerEditor::pickMod(int which, const QString& mod) {
    if (!build_ || slot_ < 0) return;
    nlohmann::json e = skillAt(slot_);
    if (e.value("name", "").empty()) return;
    putMod(e, which, mod.toStdString());
    setSkillAt(slot_, e);
    modTab_ = which;
    apply();
}

// A new follower keeps the equipped skills that still fit (same type, within its slots); its Initial Skill is the one
// picked with it.
void FollowerEditor::chooseFollower(int letterIndex, const QString& initialSkill) {
    if (!build_) return;
    nlohmann::json& f = follower();
    if (letterIndex < 0 || letterIndex >= static_cast<int>(followers_["letters"].size())) {
        f.erase("letter");
    } else {
        const nlohmann::json* before = letterOf(f, followers_);
        const auto& l = followers_["letters"][letterIndex];
        f["letter"] = {{"title", l.value("title", "")}, {"rarity", l.value("rarity", "")}, {"slots", l.value("slots", 0)}};
        f["name"] = l.value("title", "");
        f["innate"] = initialSkill.isEmpty() ? nlohmann::json::object()
                                             : nlohmann::json{{"name", initialSkill.toStdString()}, {"supports", nlohmann::json::array()}};
        if (!before || before->value("type", "") != l.value("type", "")) f["skills"] = nlohmann::json::array();
        if (f.contains("skills") && f["skills"].is_array())
            while (static_cast<int>(f["skills"].size()) > l.value("slots", 0)) f["skills"].erase(f["skills"].size() - 1);
    }
    slot_ = -1;
    apply();
}

// Change Follower: the followers as tiles (type filter and search), then the chosen one's Initial Skill from its pool.
QDialog* FollowerEditor::changeFollowerDialog() {
    auto* dialog = new QDialog(this);
    dialog->setWindowTitle(tr("Change Follower"));
    dialog->resize(980, 760);
    const nlohmann::json* current = build_ ? letterOf(follower(), followers_) : nullptr;
    int chosen = -1;
    for (std::size_t i = 0; current && i < followers_["letters"].size(); ++i)
        if (&followers_["letters"][i] == current) chosen = static_cast<int>(i);
    dialog->setProperty("letter", chosen);
    dialog->setProperty("innate", chosen >= 0 ? qs(skillAt(0).value("name", "")) : QString());
    auto* layout = new QVBoxLayout(dialog);
    auto* filters = new QHBoxLayout;
    auto* type = new QComboBox;
    type->addItem(tr("All types"));
    for (const char* t : {"Lone Wolf", "Mammoth", "Witch Rat", "Lion Queen"}) type->addItem(lang::skill(t), QString(t));
    auto* search = new QLineEdit;
    search->setPlaceholderText(tr("Search followers"));
    search->setClearButtonEnabled(true);
    filters->addWidget(type);
    filters->addWidget(search, 1);
    layout->addLayout(filters);
    auto* grid = new TileGrid;
    auto* gridScroll = new QScrollArea;
    gridScroll->setWidgetResizable(true);
    gridScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    gridScroll->setWidget(grid);
    layout->addWidget(gridScroll, 3);
    auto* initialHead = new QLabel;
    layout->addWidget(initialHead);
    auto* rowScroll = new QScrollArea;
    rowScroll->setWidgetResizable(true);
    rowScroll->setFrameShape(QFrame::NoFrame);
    rowScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* rowHolder = new QWidget;
    auto* rows = new QVBoxLayout(rowHolder);
    rows->setSpacing(6);
    rows->addStretch();
    rowScroll->setWidget(rowHolder);
    layout->addWidget(rowScroll, 2);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto* none = buttons->addButton(tr("No follower (custom affixes)"), QDialogButtonBox::ResetRole);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(none, &QPushButton::clicked, dialog, [dialog] {
        dialog->setProperty("letter", -1);
        dialog->setProperty("innate", QString());
        dialog->accept();
    });

    auto rebuild = std::make_shared<std::function<void()>>();
    *rebuild = [this, dialog, type, search, grid, rows, initialHead, buttons, rebuild, current] {
        const int letter = dialog->property("letter").toInt();
        const QString innate = dialog->property("innate").toString();
        std::vector<ItemTile*> tiles;
        for (std::size_t i = 0; i < followers_["letters"].size(); ++i) {
            const auto& l = followers_["letters"][i];
            const QString name = letterName(l), rarity = rarityName(l.value("rarity", ""));
            if (type->currentIndex() > 0 && qs(l.value("type", "")) != type->currentData().toString()) continue;
            const QString needle = search->text().trimmed();
            if (!needle.isEmpty() && !QStringList{name, rarity, lang::skill(qs(l.value("type", ""))), qs(l.value("title", "")), qs(l.value("rarity", "")), qs(l.value("type", ""))}.join(' ').contains(needle, Qt::CaseInsensitive)) continue;
            auto* tile = new ItemTile;
            tile->setItem(static_cast<long long>(i) + 1, tileRarity(l.value("rarity", "")), followerImage(l.value("type", "")), name);
            tile->setDraggable(false);
            tile->setSelected(static_cast<int>(i) == letter);
            if (&l == current) tile->setCorner("E");
            QStringList tip = {name, QString("%1, %2").arg(rarity, slotsText(l.value("slots", 0)))};
            for (const auto& a : l["lines"]) tip << lang::text(qs(a.get<std::string>()));
            tile->setToolTip(tip.join("\n"));
            const int index = static_cast<int>(i);
            connect(tile, &ItemTile::clicked, dialog, [dialog, index, rebuild] {
                QTimer::singleShot(0, dialog, [dialog, index, rebuild] {
                    if (dialog->property("letter").toInt() != index) {
                        dialog->setProperty("letter", index);
                        dialog->setProperty("innate", QString());
                    }
                    (*rebuild)();
                });
            });
            tiles.push_back(tile);
        }
        grid->setTiles(tiles);
        clearLayout(rows, 1);
        const nlohmann::json* l = letter >= 0 ? &followers_["letters"][letter] : nullptr;
        initialHead->setText(l ? tr("<b>Initial Skill</b> of %1 (%2, %3): it stays once chosen")
                                     .arg(letterName(*l), rarityName(l->value("rarity", "")), slotsText(l->value("slots", 0)))
                               : tr("<b>Initial Skill</b>: choose a follower first"));
        if (l)
            for (const auto& s : (*l)["skills"]) {
                const QString skill = qs(s.get<std::string>());
                QStringList text = {lang::skill(skill)};
                if (const nlohmann::json* c = card(skills_, s.get<std::string>())) text << linesShown(skillLines(*c));
                auto* row = new PickRow;
                row->setContent(text.join("\n"), {}, {}, true, {});
                row->setSelected(skill == innate);
                connect(row, &PickRow::clicked, dialog, [dialog, skill, rebuild] {
                    QTimer::singleShot(0, dialog, [dialog, skill, rebuild] {
                        dialog->setProperty("innate", skill);
                        (*rebuild)();
                    });
                });
                rows->insertWidget(rows->count() - 1, row);
            }
        buttons->button(QDialogButtonBox::Ok)->setEnabled(l && (!innate.isEmpty() || (*l)["skills"].empty()));
    };
    connect(type, &QComboBox::currentIndexChanged, dialog, [rebuild] { (*rebuild)(); });
    connect(search, &QLineEdit::textChanged, dialog, [rebuild] { (*rebuild)(); });
    (*rebuild)();
    return dialog;
}

void FollowerEditor::changeFollower() {
    if (!build_) return;
    QDialog* dialog = changeFollowerDialog();
    if (dialog->exec() == QDialog::Accepted) chooseFollower(dialog->property("letter").toInt(), dialog->property("innate").toString());
    dialog->deleteLater();
}

void FollowerEditor::showSkillCard(int slot) {
    if (slot < 0 || slot >= kSkills) return;
    showCard(skillAt(slot).value("name", ""), skillAt(slot), QRect(hex_[slot]->mapToGlobal(QPoint(0, 0)), hex_[slot]->size()));
}

QString FollowerEditor::followerName() const { return name_->text(); }

QPixmap FollowerEditor::followerPortrait() const { return portrait_->pixmap(); }

void FollowerEditor::showSkillCardAt(int slot, const QRect& anchor) {
    if (slot < 0 || slot >= kSkills || !build_) return;
    showCard(skillAt(slot).value("name", ""), skillAt(slot), anchor);
}

void FollowerEditor::hideSkillCard() { card_->hide(); }

QString FollowerEditor::importSkill(const nlohmann::json& entry) {
    if (build_ && entry.contains("letter")) {
        const nlohmann::json* letter = letterOf(entry, followers_);
        const auto& letters = followers_["letters"];
        for (std::size_t i = 0; letter && i < letters.size(); ++i)
            if (&letters[i] == letter) {
                const nlohmann::json innate = entry.value("innate", nlohmann::json::object());
                chooseFollower(static_cast<int>(i), qs(innate.value("name", "")));
                setSkillAt(0, innate);
                apply();
                return {};
            }
        return tr("%1 is not a follower the app knows").arg(lang::name(qs(entry.value("name", ""))));
    }
    if (!build_ || slot_ < 0) return tr("Open a skill slot first");
    const std::string name = entry.value("name", "");
    if (slot_ == 0) {
        if (skillAt(0).value("name", "") != name) return tr("The Initial Skill is %1, not %2").arg(lang::skill(qs(skillAt(0).value("name", ""))), lang::skill(qs(name)));
    } else if (const nlohmann::json* c = card(skills_, name); !c) {
        return tr("%1 is not a Tartarus skill the app knows").arg(lang::skill(qs(name)));
    } else if (const QString why = whyNot(slot_, *c); !why.isEmpty()) {
        return why;
    }
    nlohmann::json e = slot_ == 0 ? skillAt(0) : nlohmann::json{{"name", name}};
    e["supports"] = entry.value("supports", nlohmann::json::array());
    if (entry.contains("tempered")) e["tempered"] = entry["tempered"];
    else e.erase("tempered");
    setSkillAt(slot_, e);
    modTab_ = 0;
    apply();
    return {};
}

void FollowerEditor::fillTile(ItemTile* tile, long long id, const nlohmann::json& entry) const {
    const std::string name = entry.value("name", "");
    if (const nlohmann::json* letter = letterOf(entry, followers_)) {
        tile->setItem(id, "legendary", followerImage(letter->value("type", "")), lang::name(qs(name)));
        return;
    }
    tile->setItem(id, isOrigin(name) ? "legendary" : "crafted", followerSkillImage(name), lang::skill(qs(name)));
}

void FollowerEditor::showSkillCardFor(const nlohmann::json& entry, const QStringList& checks, const QRect& anchor) {
    // A follower shows its Initial Skill's card under the letter's name.
    const bool follower = entry.contains("letter");
    const nlohmann::json skill = follower ? entry.value("innate", nlohmann::json::object()) : entry;
    showCard(skill.value("name", ""), skill, anchor);
    if (!card_->isVisible()) return;
    if (follower) {
        const nlohmann::json letter = entry["letter"];
        auto* head = named(tr("%1 (%2), Initial Skill:").arg(lang::name(qs(letter.value("title", ""))), rarityName(letter.value("rarity", ""))),
                            "color: #f0a050; background: transparent;", 1.1);
        static_cast<QVBoxLayout*>(card_->layout())->insertWidget(0, head);
    }
    for (const QString& c : checks) {
        auto* label = styled(QString("<span style='color:%1;'>%2</span>").arg(checkcolour::name(), tr("Check: %1").arg(c.toHtmlEscaped())), "background: transparent;");
        label->setTextFormat(Qt::RichText);
        label->setWordWrap(true);
        card_->layout()->addWidget(label);
    }
    fitHoverCard(card_);
}

// A Tartarus skill's card as the game's (owner's screenshots, 2026-10-31): its name (red for an Origin Tartarus skill),
// tags, Cast Speed and Cooldown, "Tempered", the supports (T1) and tempered mod (T0) with their affixes, Skill Details.
void FollowerEditor::showCard(const std::string& name, const nlohmann::json& entry, const QRect& anchor) {
    const nlohmann::json* c = card(skills_, name);
    if (!c) {
        card_->hide();
        return;
    }
    QLayout* layout = card_->layout();
    while (QLayoutItem* item = layout->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        if (QLayout* l = item->layout()) clearLayout(l);
        delete item;
    }
    const bool origin = isOrigin(name);
    card_->setStyleSheet(QString("#followerCard { border-radius: " + QString::number(theme::radius()) + "px; border: 1px solid %1; background: qlineargradient(x1:0, y1:0, x2:0, y2:1, "
                                 "stop:0 %2, stop:0.22 #2a2522, stop:1 #201d1b); }")
                             .arg(origin ? "#a8403a" : "#a87038", origin ? "#5e2420" : "#5e3a1e"));
    auto* v = static_cast<QVBoxLayout*>(layout);
    auto* head = new QHBoxLayout;
    auto* title = named(lang::skill(qs(name)), QString("color: %1; background: transparent;").arg(origin ? "#ff6a5a" : "#f0a050"), 1.3);
    title->setWordWrap(true);
    head->addWidget(title, 1);
    auto* icon = new QLabel;
    const QPixmap picture = followerSkillImage(name);
    if (!picture.isNull()) icon->setPixmap(picture.scaled(52, 52, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    icon->setStyleSheet("background: transparent;");
    head->addWidget(icon, 0, Qt::AlignTop);
    v->addLayout(head);
    QStringList chips;
    for (const auto& t : c->value("tags", nlohmann::json::array()))
        chips << QString("<span style='background:#3c3836; color:#d8d2c8;'>&nbsp;%1&nbsp;</span>").arg(lang::skill(qs(t.get<std::string>())).toHtmlEscaped().replace(" ", "&nbsp;"));
    auto* tags = styled(chips.join(" "), "background: transparent;");
    tags->setTextFormat(Qt::RichText);
    tags->setWordWrap(true);
    v->addWidget(tags);
    QStringList stats;
    const nlohmann::json statList = c->value("stats", nlohmann::json::object());
    for (const auto& [key, value] : statList.items())
        if (SkillCard::showsStat(qs(key))) stats << QString("%1 %2").arg(lang::skill(qs(key)), lang::skill(value.is_string() ? qs(value.get<std::string>()) : qs(value.dump())));
    if (!stats.isEmpty()) v->addWidget(styled(stats.join("\n"), "color: #d8d2c8; background: transparent;"));
    const std::string tempered = entry.value("tempered", "");
    if (!tempered.empty()) v->addWidget(styled("<u>" + tr("Tempered") + "</u>", "color: #b48cf0; background: transparent;"));
    auto addMod = [&](const std::string& mod, bool isTempered) {
        if (mod.empty()) return;
        auto* row = new QHBoxLayout;
        auto* box = new QLabel;
        box->setPixmap(tierBox(isTempered ? "T0" : "T1", tierColor(isTempered ? 0 : 1)));
        box->setStyleSheet("background: transparent;");
        row->addWidget(box, 0, Qt::AlignTop);
        QStringList text = {QString("<u>%1</u>").arg(lang::name(qs(mod)).toHtmlEscaped())};
        if (const nlohmann::json* m = poolMod(followers_, name, mod, isTempered ? "temper" : "drop"))
            for (const auto& l : (*m)["lines"]) text << QString("<span style='color:#a39a8c;'>%1</span>").arg(keywords::html(lang::text(qs(l.get<std::string>()))));
        auto* label = styled(text.join("<br>"), "color: #6fd0e8; background: transparent;");
        label->setTextFormat(Qt::RichText);
        label->setWordWrap(true);
        row->addWidget(label, 1);
        v->addLayout(row);
    };
    for (const auto& s : entry.value("supports", nlohmann::json::array()))
        if (s.is_string()) addMod(s.get<std::string>(), false);
    addMod(tempered, true);
    v->addWidget(styled(tr("Skill Details"), "color: #d8d2c8; background: #3a3633; padding: 3px;"));
    auto* details = styled(linesShown(skillLines(*c)).join("\n"), "color: #ece5dc; background: transparent;");
    details->setWordWrap(true);
    v->addWidget(details);
    if (const std::string r = c->value("restriction", ""); !r.empty()) {
        auto* restriction = styled(lang::text(qs(r)), "color: #a39a8c; background: transparent;");
        restriction->setWordWrap(true);
        v->addWidget(restriction);
    }
    fitHoverCard(card_);
    // Beside the hex, kept on its screen.
    QPoint at = anchor.topRight() + QPoint(10, 0);
    if (const QScreen* screen = QGuiApplication::screenAt(anchor.center())) {
        const QRect area = screen->availableGeometry();
        if (at.x() + card_->width() > area.right()) at.setX(anchor.left() - card_->width() - 10);
        at.setY(std::clamp(at.y(), area.top(), std::max(area.top(), area.bottom() - card_->height())));
    }
    card_->move(keywords::place(card_, at, card_->size()));
    card_->show();
    card_->raise();
}

bool FollowerEditor::eventFilter(QObject* watched, QEvent* event) {
    if (auto* hex = qobject_cast<HexButton*>(watched)) {
        if (event->type() == QEvent::Enter) {
            if (const QVariant slot = hex->property("slot"); slot.isValid()) {
                showSkillCard(slot.toInt());
            } else {
                const std::string name = hex->property("skill").toString().toStdString();
                const nlohmann::json entry = slot_ > 0 && skillAt(slot_).value("name", "") == name ? skillAt(slot_) : nlohmann::json::object();
                showCard(name, entry, QRect(hex->mapToGlobal(QPoint(0, 0)), hex->size()));
            }
        } else if (event->type() == QEvent::Leave || event->type() == QEvent::Hide || event->type() == QEvent::MouseButtonPress) {
            card_->hide();
        }
    }
    return QWidget::eventFilter(watched, event);
}
