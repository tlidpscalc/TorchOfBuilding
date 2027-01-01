#include "ConfigCatalog.h"
#include "ConfigPage.h"

#include <map>
#include <set>
#include <string_view>

namespace {

using G = ConfigGroup;
using K = ConfigKind;

struct Row {
    const char* name;
    const char* label;
    G group;
    K kind;
    bool advanced = false;
    double step = 1.0;
};

// The wording each name shows (owner, 2026-11-11: "certain wordings aren't very good"). Switches read as statements
// with Off / On beside them; values say what they count. Game terms keep the game's capitals. In English here: marked for
// the translators and shown by configLabelShown().
const Row kRows[] = {
    // General
    {"damage cap", QT_TRANSLATE_NOOP("ConfigPage", "Game's damage cap (15T per second)"), G::General, K::Flag},
    {"damage cap per window", QT_TRANSLATE_NOOP("ConfigPage", "Damage cap per 0.2 s window (3T)"), G::General, K::Flag},
    {"fight duration", QT_TRANSLATE_NOOP("ConfigPage", "Fight length (s, 0 = endless)"), G::General, K::Number},
    {"character level", QT_TRANSLATE_NOOP("ConfigPage", "Character level"), G::General, K::Count},
    {"weakness infiltration minion bug", QT_TRANSLATE_NOOP("ConfigPage", "Weakness Infiltration minion bug"), G::General, K::Flag},
    {"path of flames reaped twice", QT_TRANSLATE_NOOP("ConfigPage", "Path of Flames: Reaps count it twice (staying on the enemy)"), G::General, K::Flag},
    {"whirlwind blade shotgun bug", QT_TRANSLATE_NOOP("ConfigPage", "Whirlwind Blade Shotgun bug (every blade falls off)"), G::General, K::Flag},
    {"whirlwind blade flying time", QT_TRANSLATE_NOOP("ConfigPage", "Whirlwind Blade flight to the dummy (s)"), G::General, K::Number},
    {"chilling spike large blades hitting", QT_TRANSLATE_NOOP("ConfigPage", "Chilling Spike large blades hitting the dummy"), G::General, K::Count},
    {"sparkle hits a cast", QT_TRANSLATE_NOOP("ConfigPage", "Sparkle hits a cast"), G::General, K::Count},
    {"afterwave second voltage share", QT_TRANSLATE_NOOP("ConfigPage", "Afterwave second Voltage's share of one (0-1)"), G::General, K::Number},
    {"cast spread frames", QT_TRANSLATE_NOOP("ConfigPage", "Frames between Tangle casts"), G::General, K::Count, true},

    // You, in combat
    {"standing still while attacking", QT_TRANSLATE_NOOP("ConfigPage", "Standing still while attacking"), G::Combat, K::Flag},
    {"moved recently", QT_TRANSLATE_NOOP("ConfigPage", "Moved recently"), G::Combat, K::Flag},
    {"recently moved more than 5 m", QT_TRANSLATE_NOOP("ConfigPage", "Moved more than 5 m recently"), G::Combat, K::Flag},
    {"minions moved recently", QT_TRANSLATE_NOOP("ConfigPage", "Minions moved more than 10 m recently"), G::Combat, K::Flag},
    {"metres moved recently", QT_TRANSLATE_NOOP("ConfigPage", "Metres moved recently"), G::Combat, K::Number},
    {"metres moved per second", QT_TRANSLATE_NOOP("ConfigPage", "Metres moved per second"), G::Combat, K::Number},
    {"constantly moving", QT_TRANSLATE_NOOP("ConfigPage", "Are you constantly moving?"), G::Combat, K::Flag},
    {"standing on a terra", QT_TRANSLATE_NOOP("ConfigPage", "Are you standing on a Terra?"), G::Combat, K::Flag},
    {"used mobility skill recently", QT_TRANSLATE_NOOP("ConfigPage", "Used a Mobility Skill recently"), G::Combat, K::Flag},
    {"mobility skills cast recently", QT_TRANSLATE_NOOP("ConfigPage", "Mobility Skills cast recently"), G::Combat, K::Count},
    {"mobility cast time", QT_TRANSLATE_NOOP("ConfigPage", "Mobility Skill cast time (s)"), G::Combat, K::Number, false, 0.05},
    {"dual wielding", QT_TRANSLATE_NOOP("ConfigPage", "Dual wielding"), G::Combat, K::Flag},
    {"low life", QT_TRANSLATE_NOOP("ConfigPage", "On Low Life"), G::Combat, K::Flag},
    {"taking damage over time", QT_TRANSLATE_NOOP("ConfigPage", "Taking Damage Over Time"), G::Combat, K::Flag},
    {"life lost", QT_TRANSLATE_NOOP("ConfigPage", "Life lost (%)"), G::Combat, K::Percent},
    {"missing life", QT_TRANSLATE_NOOP("ConfigPage", "Missing Life (%)"), G::Combat, K::Percent, true},
    {"lost life recently", QT_TRANSLATE_NOOP("ConfigPage", "Lost Life recently"), G::Combat, K::Flag},
    {"taken damage recently", QT_TRANSLATE_NOOP("ConfigPage", "Taken damage recently"), G::Combat, K::Flag},
    {"been hit recently", QT_TRANSLATE_NOOP("ConfigPage", "Been hit recently"), G::Combat, K::Flag},
    {"spirit magus nearby", QT_TRANSLATE_NOOP("ConfigPage", "A Spirit Magus is Nearby"), G::Combat, K::Flag},
    {"blocked recently", QT_TRANSLATE_NOOP("ConfigPage", "Blocked recently"), G::Combat, K::Flag},
    {"dealt a critical strike recently", QT_TRANSLATE_NOOP("ConfigPage", "Dealt a Critical Strike recently"), G::Combat, K::Flag},
    {"defeated an enemy recently", QT_TRANSLATE_NOOP("ConfigPage", "Defeated an enemy recently"), G::Combat, K::Flag},
    {"used restoration skill recently", QT_TRANSLATE_NOOP("ConfigPage", "Used a Restoration Skill recently"), G::Combat, K::Flag},
    {"used main skill recently", QT_TRANSLATE_NOOP("ConfigPage", "Used a Main Skill recently"), G::Combat, K::Flag},
    {"sentry skill cast recently", QT_TRANSLATE_NOOP("ConfigPage", "Cast a Sentry Skill recently"), G::Combat, K::Flag},
    {"sentry skill used in the last second", QT_TRANSLATE_NOOP("ConfigPage", "Used a Sentry Skill in the last 1 s"), G::Combat, K::Flag},
    {"you are ignited", QT_TRANSLATE_NOOP("ConfigPage", "You are Ignited"), G::Combat, K::Flag},
    {"elixir skill active", QT_TRANSLATE_NOOP("ConfigPage", "An Elixir Skill is active"), G::Combat, K::Flag},
    {"elixir skills cast recently", QT_TRANSLATE_NOOP("ConfigPage", "Elixir Skills cast recently"), G::Combat, K::Count},
    {"focus blessing", QT_TRANSLATE_NOOP("ConfigPage", "Focus Blessing stacks"), G::Combat, K::Count},
    {"agility blessing", QT_TRANSLATE_NOOP("ConfigPage", "Agility Blessing stacks"), G::Combat, K::Count},
    {"tenacity blessing", QT_TRANSLATE_NOOP("ConfigPage", "Tenacity Blessing stacks"), G::Combat, K::Count},
    {"fortitude stacks", QT_TRANSLATE_NOOP("ConfigPage", "Fortitude stacks"), G::Combat, K::Count},
    {"fervor", QT_TRANSLATE_NOOP("ConfigPage", "Fervor"), G::Combat, K::Flag},
    {"fervor rating", QT_TRANSLATE_NOOP("ConfigPage", "Fervor Rating"), G::Combat, K::Count},
    {"nether king: projection", QT_TRANSLATE_NOOP("ConfigPage", "Nether King: Projection stacks"), G::Combat, K::Count},
    {"blur rating", QT_TRANSLATE_NOOP("ConfigPage", "Blur Rating"), G::Combat, K::Count},
    {"hasten", QT_TRANSLATE_NOOP("ConfigPage", "Hasten"), G::Combat, K::Flag},
    {"barrier is active", QT_TRANSLATE_NOOP("ConfigPage", "Barrier active"), G::Combat, K::Flag},
    {"hardened barrier is active", QT_TRANSLATE_NOOP("ConfigPage", "Hardened Barrier active"), G::Combat, K::Flag},
    {"having deflection", QT_TRANSLATE_NOOP("ConfigPage", "Having Deflection"), G::Combat, K::Flag},
    {"unique kismets installed", QT_TRANSLATE_NOOP("ConfigPage", "Unique Kismets installed"), G::Combat, K::Count, true},
    {"attack aggression", QT_TRANSLATE_NOOP("ConfigPage", "Attack Aggression"), G::Combat, K::Flag},
    {"has minions", QT_TRANSLATE_NOOP("ConfigPage", "You have Minions"), G::Combat, K::Flag},
    {"you hit the enemy", QT_TRANSLATE_NOOP("ConfigPage", "Your own skills hit the enemy"), G::Combat, K::Flag},
    {"sealed mana and life", QT_TRANSLATE_NOOP("ConfigPage", "Mana and Life sealed"), G::Combat, K::Flag},
    {"selves of all realms active", QT_TRANSLATE_NOOP("ConfigPage", "Selves of All Realms active"), G::Combat, K::Flag},
    {"frost shield is active", QT_TRANSLATE_NOOP("ConfigPage", "Frost Shield active"), G::Combat, K::Flag},
    {"pure heart is active", QT_TRANSLATE_NOOP("ConfigPage", "Pure Heart active"), G::Combat, K::Flag},
    {"energy shield is active", QT_TRANSLATE_NOOP("ConfigPage", "Energy Shield active"), G::Combat, K::Flag},
    {"stands still to trigger gear skills", QT_TRANSLATE_NOOP("ConfigPage", "Standing still for gear-triggered skills"), G::Combat, K::Flag},
    {"auras", QT_TRANSLATE_NOOP("ConfigPage", "Auras affecting you"), G::Combat, K::Count},
    {"warcries cast recently", QT_TRANSLATE_NOOP("ConfigPage", "Warcries cast recently"), G::Combat, K::Count},
    {"main spell skill casts recently", QT_TRANSLATE_NOOP("ConfigPage", "Main Spell Skill casts recently"), G::Combat, K::Count, true},
    {"main attack skill casts recently", QT_TRANSLATE_NOOP("ConfigPage", "Main Attack Skill casts recently"), G::Combat, K::Count, true},
    {"empower or defensive skills cast recently", QT_TRANSLATE_NOOP("ConfigPage", "Empower or Defensive Skills cast recently"), G::Combat, K::Count, true},
    {"spell projectiles generated recently", QT_TRANSLATE_NOOP("ConfigPage", "Spell Projectiles generated recently"), G::Combat, K::Count, true},
    {"spell bursts triggered recently", QT_TRANSLATE_NOOP("ConfigPage", "Spell Bursts triggered recently"), G::Combat, K::Count, true},
    {"numbed inflicted recently", QT_TRANSLATE_NOOP("ConfigPage", "Numbed inflicted recently"), G::Combat, K::Count, true},
    {"ignite inflicted recently", QT_TRANSLATE_NOOP("ConfigPage", "Ignite inflicted recently"), G::Combat, K::Count, true},
    {"combo finisher cast recently", QT_TRANSLATE_NOOP("ConfigPage", "Combo Finishers cast recently"), G::Combat, K::Count, true},
    {"channeled skill uses recently", QT_TRANSLATE_NOOP("ConfigPage", "Channeled Skill uses recently"), G::Combat, K::Count},
    {"this effect is ready or triggered", QT_TRANSLATE_NOOP("ConfigPage", "Indomitable ready or triggered"), G::Combat, K::Flag},
    {"non-critical strikes recently", QT_TRANSLATE_NOOP("ConfigPage", "Non-Critical Strikes recently"), G::Combat, K::Count, true},
    {"wilt inflicted recently", QT_TRANSLATE_NOOP("ConfigPage", "Wilt stacks inflicted recently"), G::Combat, K::Count, true},
    {"spirit magi", QT_TRANSLATE_NOOP("ConfigPage", "Spirit Magi you have"), G::Skills, K::Count},
    {"minions you have", QT_TRANSLATE_NOOP("ConfigPage", "Minions you have"), G::Skills, K::Count},
    {"minion critical strikes recently", QT_TRANSLATE_NOOP("ConfigPage", "Minion Critical Strikes recently"), G::Combat, K::Count, true},
    {"skill casts recently", QT_TRANSLATE_NOOP("ConfigPage", "Skills cast recently"), G::Combat, K::Count, true},
    {"hits recently", QT_TRANSLATE_NOOP("ConfigPage", "Hits recently"), G::Combat, K::Count, true},
    {"life consumed recently", QT_TRANSLATE_NOOP("ConfigPage", "Life consumed recently"), G::Combat, K::Number},
    {"entered low life uptime", QT_TRANSLATE_NOOP("ConfigPage", "Time after entering Low Life (0 to 1)"), G::Combat, K::Number},
    {"life points consumed recently", QT_TRANSLATE_NOOP("ConfigPage", "Life points consumed recently"), G::Combat, K::Number},
    {"mana consumed recently", QT_TRANSLATE_NOOP("ConfigPage", "Mana consumed recently"), G::Combat, K::Number},
    {"focus pts gained recently", QT_TRANSLATE_NOOP("ConfigPage", "Focus Pts gained recently"), G::Combat, K::Count},
    {"projectiles generated recently", QT_TRANSLATE_NOOP("ConfigPage", "Projectiles fired recently"), G::Combat, K::Count, true},
    {"breeze stacks", QT_TRANSLATE_NOOP("ConfigPage", "Breeze stacks"), G::Combat, K::Count},
    {"stalker active", QT_TRANSLATE_NOOP("ConfigPage", "Stalker active"), G::Combat, K::Flag},
    {"hunting instinct up", QT_TRANSLATE_NOOP("ConfigPage", "Hunting Instinct uptime (0 to 1)"), G::Combat, K::Number},
    {"eternal morale stacks", QT_TRANSLATE_NOOP("ConfigPage", "Eternal Morale stacks"), G::Combat, K::Count},
    {"eternal nightmare stacks", QT_TRANSLATE_NOOP("ConfigPage", "Eternal Nightmare stacks"), G::Combat, K::Count},
    {"eternal shadow stacks", QT_TRANSLATE_NOOP("ConfigPage", "Eternal Shadow stacks"), G::Combat, K::Count},
    {"eternal guard stacks", QT_TRANSLATE_NOOP("ConfigPage", "Eternal Guard stacks"), G::Combat, K::Count},
    {"eternal reign stacks", QT_TRANSLATE_NOOP("ConfigPage", "Eternal Reign stacks"), G::Combat, K::Count},
    {"stalker stacks", QT_TRANSLATE_NOOP("ConfigPage", "Stalker stacks"), G::Combat, K::Count},
    {"renown stacks", QT_TRANSLATE_NOOP("ConfigPage", "Renown stacks"), G::Combat, K::Count},
    {"pure heart stacks", QT_TRANSLATE_NOOP("ConfigPage", "Pure Heart stacks"), G::Combat, K::Count},
    {"feline stimulant stacks", QT_TRANSLATE_NOOP("ConfigPage", "Feline Stimulant stacks"), G::Combat, K::Count},
    {"evasions in the last 10 s", QT_TRANSLATE_NOOP("ConfigPage", "Evasions in the last 10 s"), G::Combat, K::Count},
    {"evasions in the last 60 s", QT_TRANSLATE_NOOP("ConfigPage", "Evasions in the last 60 s"), G::Combat, K::Count},
    {"reconjuring life restoration", QT_TRANSLATE_NOOP("ConfigPage", "Reconjuring Life restored (% a second)"), G::Skills, K::Percent},

    // The enemy
    {"enemy level", QT_TRANSLATE_NOOP("ConfigPage", "Enemy level"), G::Enemy, K::Count},
    {"enemy accuracy", QT_TRANSLATE_NOOP("ConfigPage", "Enemy Accuracy"), G::Enemy, K::Count, false, 10.0},
    {"enemy count", QT_TRANSLATE_NOOP("ConfigPage", "Enemies in the fight"), G::Enemy, K::Count},
    {"seconds between enemy hits", QT_TRANSLATE_NOOP("ConfigPage", "Enemy hits you every (s, 0 = one hit)"), G::Enemy, K::Number, false, 0.5},
    {"enemies defeated per second", QT_TRANSLATE_NOOP("ConfigPage", "Enemies you defeat a second"), G::Enemy, K::Number, false, 0.5},
    {"energy shield is not full", QT_TRANSLATE_NOOP("ConfigPage", "Energy Shield is not full"), G::Combat, K::Flag},
    {"life and energy shield below half", QT_TRANSLATE_NOOP("ConfigPage", "Life and Energy Shield both below 50%"), G::Combat, K::Flag},
    {"minions linked", QT_TRANSLATE_NOOP("ConfigPage", "Minions your Mind Control links to"), G::Combat, K::Count},
    {"stack of deflection", QT_TRANSLATE_NOOP("ConfigPage", "Stacks of Deflection"), G::Combat, K::Count},
    {"enemy critical strike chance", QT_TRANSLATE_NOOP("ConfigPage", "Enemy Critical Strike Chance (5% if unset)"), G::Enemy, K::Percent},
    {"enemy critical strike damage", QT_TRANSLATE_NOOP("ConfigPage", "Enemy Critical Strike Damage (150% if unset)"), G::Enemy, K::Percent},
    {"not fighting an elite", QT_TRANSLATE_NOOP("ConfigPage", "Enemy is not an Elite"), G::Enemy, K::Flag},
    {"enemy locked on", QT_TRANSLATE_NOOP("ConfigPage", "Enemy is Locked On (Track)"), G::Enemy, K::Flag},
    {"metres from the dummy", QT_TRANSLATE_NOOP("ConfigPage", "Distance to the enemy (m)"), G::Enemy, K::Number, false, 0.5},
    {"not nearby the enemy", QT_TRANSLATE_NOOP("ConfigPage", "Farther than 6 m (not Nearby)"), G::Enemy, K::Flag},
    {"not in proximity of the enemy", QT_TRANSLATE_NOOP("ConfigPage", "Farther than 4 m (not in Proximity)"), G::Enemy, K::Flag},
    {"enemy not at close range", QT_TRANSLATE_NOOP("ConfigPage", "Farther than 3 m (close-range bonuses off)"), G::Enemy, K::Flag},
    {"enemy not at the center", QT_TRANSLATE_NOOP("ConfigPage", "Not at the center of the skill's area"), G::Enemy, K::Flag},
    {"a boss is nearby", QT_TRANSLATE_NOOP("ConfigPage", "A Boss is Nearby"), G::Enemy, K::Flag},
    {"common enemies nearby", QT_TRANSLATE_NOOP("ConfigPage", "Common enemies are Nearby"), G::Enemy, K::Flag},
    {"enemy at low life", QT_TRANSLATE_NOOP("ConfigPage", "Enemy on Low Life"), G::Enemy, K::Flag},
    {"enemy at full life", QT_TRANSLATE_NOOP("ConfigPage", "Enemy on full Life"), G::Enemy, K::Flag},
    {"enemy low life uptime", QT_TRANSLATE_NOOP("ConfigPage", "Enemy on Low Life (% of the fight)"), G::Enemy, K::Percent},
    {"enemy outside the solar ring", QT_TRANSLATE_NOOP("ConfigPage", "Enemy outside the Solar Ring"), G::Enemy, K::Flag},
    {"enemies nearby", QT_TRANSLATE_NOOP("ConfigPage", "Enemies Nearby"), G::Enemy, K::Count},
    {"enemies in proximity", QT_TRANSLATE_NOOP("ConfigPage", "Enemies in Proximity"), G::Enemy, K::Count},
    {"enemies affected by warcry", QT_TRANSLATE_NOOP("ConfigPage", "Enemies hit by your Warcry"), G::Enemy, K::Count},
    {"projectiles hitting the dummy", QT_TRANSLATE_NOOP("ConfigPage", "Projectiles hitting the enemy"), G::Enemy, K::Count},
    {"icy blades hitting the dummy", QT_TRANSLATE_NOOP("ConfigPage", "Icy Blades hitting the enemy"), G::Enemy, K::Count},
    {"out of hammer of ash pummel range", QT_TRANSLATE_NOOP("ConfigPage", "Out of Hammer of Ash pummel range"), G::Enemy, K::Flag},
    {"frost impact waves hitting", QT_TRANSLATE_NOOP("ConfigPage", "Frost Impact waves hitting the dummy on a use with a Demolisher Charge"), G::Enemy, K::Count},
    {"blast quake explosion sets hitting", QT_TRANSLATE_NOOP("ConfigPage", "Blast Quake explosion sets hitting the dummy (up to 3)"), G::Enemy, K::Count},
    {"hammer of ash embers hitting the dummy", QT_TRANSLATE_NOOP("ConfigPage", "Number of Hammer of Ash explosions hitting dummy"), G::Enemy, K::Count},
    {"bomb projectiles hitting the dummy", QT_TRANSLATE_NOOP("ConfigPage", "Bomb Projectiles hitting the enemy"), G::Enemy, K::Count},
    {"psionic missiles hitting the dummy", QT_TRANSLATE_NOOP("ConfigPage", "Psionic Missiles hitting the dummy"), G::Enemy, K::Count},
    {"fire torrents hitting the dummy", QT_TRANSLATE_NOOP("ConfigPage", "Flame Slash's Fire Torrents hitting the dummy"), G::Enemy, K::Count},
    {"explosive arrows hitting the dummy", QT_TRANSLATE_NOOP("ConfigPage", "Explosive Arrows hitting the dummy"), G::Enemy, K::Count},
    {"rain of arrows projectiles hitting the dummy", QT_TRANSLATE_NOOP("ConfigPage", "Rain of Arrows projectiles hitting the dummy"), G::Enemy, K::Count},
    {"sweeping fury projectiles hitting dummy", QT_TRANSLATE_NOOP("ConfigPage", "Sweeping Fury ring projectiles hitting the enemy"), G::Enemy, K::Count},
    {"ring of blades hits per blade", QT_TRANSLATE_NOOP("ConfigPage", "Ring of Blades hits per blade"), G::Enemy, K::Count},
    {"minions with blades hitting", QT_TRANSLATE_NOOP("ConfigPage", "Minions whose Ring of Blades hits"), G::Enemy, K::Count},
    {"currents targets", QT_TRANSLATE_NOOP("ConfigPage", "Targets the Currents reach"), G::Enemy, K::Count, true},

    // Debuffs on the enemy
    {"cursed", QT_TRANSLATE_NOOP("ConfigPage", "Enemy is Cursed"), G::Debuffs, K::Flag},
    {"curses on enemy", QT_TRANSLATE_NOOP("ConfigPage", "Curses on the enemy"), G::Debuffs, K::Count},
    {"curses affecting you", QT_TRANSLATE_NOOP("ConfigPage", "Curses affecting you"), G::Debuffs, K::Count},
    {"numbed", QT_TRANSLATE_NOOP("ConfigPage", "Enemy is Numbed"), G::Debuffs, K::Flag},
    {"numbed stacks", QT_TRANSLATE_NOOP("ConfigPage", "Numbed stacks"), G::Debuffs, K::Count},
    {"ignited", QT_TRANSLATE_NOOP("ConfigPage", "Enemy is Ignited"), G::Debuffs, K::Flag},
    {"wilted", QT_TRANSLATE_NOOP("ConfigPage", "Enemy is Wilted"), G::Debuffs, K::Flag},
    {"frostbitten", QT_TRANSLATE_NOOP("ConfigPage", "Enemy is Frostbitten"), G::Debuffs, K::Flag},
    {"frozen", QT_TRANSLATE_NOOP("ConfigPage", "Enemy is Frozen"), G::Debuffs, K::Flag},
    {"ignite stacks", QT_TRANSLATE_NOOP("ConfigPage", "Ignite stacks"), G::Debuffs, K::Count},
    {"paralyzed", QT_TRANSLATE_NOOP("ConfigPage", "Enemy is Paralyzed"), G::Debuffs, K::Flag},
    {"blinded", QT_TRANSLATE_NOOP("ConfigPage", "Enemy is Blinded"), G::Debuffs, K::Flag},
    {"slowed", QT_TRANSLATE_NOOP("ConfigPage", "Enemy is Slowed"), G::Debuffs, K::Flag},
    {"slow stacks", QT_TRANSLATE_NOOP("ConfigPage", "Slow stacks"), G::Debuffs, K::Count},
    {"weakened", QT_TRANSLATE_NOOP("ConfigPage", "Enemy is Weakened"), G::Debuffs, K::Flag},
    {"intimidated", QT_TRANSLATE_NOOP("ConfigPage", "Enemy is Intimidated"), G::Debuffs, K::Flag},
    {"taunted", QT_TRANSLATE_NOOP("ConfigPage", "Enemy is Taunted"), G::Debuffs, K::Flag},
    {"knocked back", QT_TRANSLATE_NOOP("ConfigPage", "Enemy is Knocked Back"), G::Debuffs, K::Flag},
    {"frostbite rating", QT_TRANSLATE_NOOP("ConfigPage", "Frostbite Rating"), G::Debuffs, K::Count},
    {"affliction", QT_TRANSLATE_NOOP("ConfigPage", "Affliction"), G::Debuffs, K::Count},
    {"laceration stacks", QT_TRANSLATE_NOOP("ConfigPage", "Laceration stacks"), G::Debuffs, K::Count},
    {"wilt stacks", QT_TRANSLATE_NOOP("ConfigPage", "Wilt stacks"), G::Debuffs, K::Count},
    {"wilt stacks recently", QT_TRANSLATE_NOOP("ConfigPage", "Wilt stacks applied recently"), G::Debuffs, K::Count},
    {"trauma stacks", QT_TRANSLATE_NOOP("ConfigPage", "Trauma stacks"), G::Debuffs, K::Count},
    {"electrify stacks", QT_TRANSLATE_NOOP("ConfigPage", "Electrify stacks"), G::Debuffs, K::Count},
    {"deterioration stacks", QT_TRANSLATE_NOOP("ConfigPage", "Deterioration stacks"), G::Debuffs, K::Count},
    {"tenacity blessing on enemy", QT_TRANSLATE_NOOP("ConfigPage", "Tenacity Blessing on the enemy"), G::Debuffs, K::Count},
    {"infiltration effects", QT_TRANSLATE_NOOP("ConfigPage", "Infiltration effects on the enemy"), G::Debuffs, K::Count},
    {"ill will stacks", QT_TRANSLATE_NOOP("ConfigPage", "Ill Will stacks"), G::Debuffs, K::Count},
    {"synergy shift stacks", QT_TRANSLATE_NOOP("ConfigPage", "Synergy Shift stacks"), G::Debuffs, K::Count},
    {"crowd control types", QT_TRANSLATE_NOOP("ConfigPage", "Crowd Control types on the enemy"), G::Debuffs, K::Count, true},

    // Skills and heroes
    {"long leaps", QT_TRANSLATE_NOOP("ConfigPage", "Leap Attack leaps far, not on the spot"), G::Skills, K::Flag},
    {"always berserk", QT_TRANSLATE_NOOP("ConfigPage", "Always in Berserk"), G::Skills, K::Flag},
    {"inside divine realm", QT_TRANSLATE_NOOP("ConfigPage", "Standing in the Divine Realm"), G::Skills, K::Flag},
    {"eternal sleep", QT_TRANSLATE_NOOP("ConfigPage", "Eternal Sleep"), G::Skills, K::Flag},
    {"your hits per second", QT_TRANSLATE_NOOP("ConfigPage", "Your own hits per second (Machine's Joy, Calibrate)"), G::Values, K::Number, true, 0.1},
    {"activated magnificent support skill", QT_TRANSLATE_NOOP("ConfigPage", "Activated Magnificent Support Skills"), G::Skills, K::Count},
    {"activated noble support skill", QT_TRANSLATE_NOOP("ConfigPage", "Activated Noble Support Skills"), G::Skills, K::Count},
    {"valkyrie's hymn stacks", QT_TRANSLATE_NOOP("ConfigPage", "Valkyrie's Hymn stacks"), G::Skills, K::Count},
    {"gale seconds", QT_TRANSLATE_NOOP("ConfigPage", "Howling Gale's time up (s, Rapid Sweep)"), G::Skills, K::Count},
    {"terra expansion seconds", QT_TRANSLATE_NOOP("ConfigPage", "Haunting Terra's expansion on average (s, Misdeeds)"), G::Skills, K::Number, false, 0.1},
    {"flame core nearby", QT_TRANSLATE_NOOP("ConfigPage", "Flame Core within 15 m (Scorching Pulse)"), G::Skills, K::Flag},
    {"minion at low life", QT_TRANSLATE_NOOP("ConfigPage", "A Minion is on Low Life"), G::Skills, K::Flag},
    {"still charge", QT_TRANSLATE_NOOP("ConfigPage", "Still Charge on every use (not only the first after stopping)"), G::Skills, K::Flag},
    {"ill omen", QT_TRANSLATE_NOOP("ConfigPage", "Ill Omen in the DPS"), G::Skills, K::Flag},
    {"onset of depravity", QT_TRANSLATE_NOOP("ConfigPage", "Onset of Depravity in the DPS"), G::Skills, K::Flag},
    {"sacrificial pawn", QT_TRANSLATE_NOOP("ConfigPage", "Sacrificial Pawn"), G::Skills, K::Flag},
    {"desecration stacks", QT_TRANSLATE_NOOP("ConfigPage", "Desecration stacks"), G::Skills, K::Count},
    {"stasis vault active", QT_TRANSLATE_NOOP("ConfigPage", "Stasis Vault active"), G::Skills, K::Flag},
    {"purgatory uptime", QT_TRANSLATE_NOOP("ConfigPage", "Purgatory uptime (%)"), G::Skills, K::Percent},
    {"frostfire rampage uptime", QT_TRANSLATE_NOOP("ConfigPage", "Frostfire Rampage uptime (%)"), G::Skills, K::Percent},
    {"big stride uptime", QT_TRANSLATE_NOOP("ConfigPage", "Big Stride: moved 8 m in the last 4 s (% of the fight)"), G::Skills, K::Percent},
    {"loud song", QT_TRANSLATE_NOOP("ConfigPage", "Loud Song (not Bard Song)"), G::Skills, K::Flag},
    {"on the tide", QT_TRANSLATE_NOOP("ConfigPage", "You are on the Tide"), G::Skills, K::Flag},
    {"enemy on the tide", QT_TRANSLATE_NOOP("ConfigPage", "Enemy is on the Tide"), G::Skills, K::Flag},
    {"no guard stacks lost", QT_TRANSLATE_NOOP("ConfigPage", "No Guard stacks lost"), G::Skills, K::Count},
    {"inside the holy domain", QT_TRANSLATE_NOOP("ConfigPage", "Standing in the Holy Domain"), G::Skills, K::Flag},
    {"entered or left the holy domain recently", QT_TRANSLATE_NOOP("ConfigPage", "Entered or left the Holy Domain recently"), G::Skills, K::Flag},
    {"murderous intent", QT_TRANSLATE_NOOP("ConfigPage", "Murderous Intent stacks"), G::Skills, K::Count},
    {"improvision stacks", QT_TRANSLATE_NOOP("ConfigPage", "Improvisation stacks"), G::Skills, K::Count},
    {"repent to the light stacks", QT_TRANSLATE_NOOP("ConfigPage", "Repent to the Light stacks"), G::Skills, K::Count},
    {"mirrored shade stacks", QT_TRANSLATE_NOOP("ConfigPage", "Mirrored Shade stacks (Icemirror)"), G::Skills, K::Count},
    {"chains of enslavement linked", QT_TRANSLATE_NOOP("ConfigPage", "Chains of Enslavement linked"), G::Skills, K::Flag},
    {"chains linked enemies", QT_TRANSLATE_NOOP("ConfigPage", "Enemies linked by Chains"), G::Skills, K::Count},
    {"realm of mercury uptime", QT_TRANSLATE_NOOP("ConfigPage", "Realm of Mercury uptime (%)"), G::Skills, K::Percent},
    {"max mercury pts", QT_TRANSLATE_NOOP("ConfigPage", "Base Max Mercury Pts"), G::Skills, K::Count},
    {"mercury pts", QT_TRANSLATE_NOOP("ConfigPage", "Mercury Pts"), G::Skills, K::Count, true},
    {"spirit magus growth", QT_TRANSLATE_NOOP("ConfigPage", "Spirit Magus Growth"), G::Skills, K::Count},
    {"your growth", QT_TRANSLATE_NOOP("ConfigPage", "Your own Growth (Circle of Life)"), G::Skills, K::Count},
    {"spirit magus types", QT_TRANSLATE_NOOP("ConfigPage", "Kinds of Spirit Magus summoned"), G::Skills, K::Count},
    {"extra magus growth", QT_TRANSLATE_NOOP("ConfigPage", "Extra Spirit Magus Growth"), G::Skills, K::Count},
    {"merged magus life regeneration", QT_TRANSLATE_NOOP("ConfigPage", "Merged Magus extra Regeneration (% a second)"), G::Skills, K::Number},
    {"troop life lost", QT_TRANSLATE_NOOP("ConfigPage", "Synthetic Troop Life lost (%)"), G::Skills, K::Percent},
    {"synthetic troop max life", QT_TRANSLATE_NOOP("ConfigPage", "Synthetic Troop Max Life"), G::Skills, K::Count, false, 100.0},
    {"synthetic troop max energy shield", QT_TRANSLATE_NOOP("ConfigPage", "Synthetic Troop Max Energy Shield"), G::Skills, K::Count, false, 100.0},
    {"recast troop skills at cast speed", QT_TRANSLATE_NOOP("ConfigPage", "Recast troop skills at Cast Speed"), G::Skills, K::Flag},
    {"command", QT_TRANSLATE_NOOP("ConfigPage", "Command"), G::Skills, K::Count},
    {"follower max spell burst", QT_TRANSLATE_NOOP("ConfigPage", "Follower's Max Spell Burst"), G::Skills, K::Count},
    {"follower hits recently", QT_TRANSLATE_NOOP("ConfigPage", "Follower hits recently"), G::Skills, K::Count},
    {"follower steep strikes recently", QT_TRANSLATE_NOOP("ConfigPage", "Follower Steep Strikes recently"), G::Skills, K::Count},
    {"follower sweep slashes recently", QT_TRANSLATE_NOOP("ConfigPage", "Follower Sweep Slashes recently"), G::Skills, K::Count},
    {"squidnova", QT_TRANSLATE_NOOP("ConfigPage", "Squidnova"), G::Skills, K::Flag},
    {"mystic spread stacks", QT_TRANSLATE_NOOP("ConfigPage", "Mystic Spread stacks"), G::Skills, K::Count},
    {"follower fearless warcry stacks", QT_TRANSLATE_NOOP("ConfigPage", "Follower's Fearless Warcry stacks"), G::Skills, K::Count},
    {"stealth stacks", QT_TRANSLATE_NOOP("ConfigPage", "Stealth stacks"), G::Skills, K::Count},
    {"follower wilt stacks", QT_TRANSLATE_NOOP("ConfigPage", "Follower's Wilt stacks"), G::Debuffs, K::Number},
    {"summon skills cast recently", QT_TRANSLATE_NOOP("ConfigPage", "Summon Skills cast recently"), G::Skills, K::Count},
    {"fortify stacks", QT_TRANSLATE_NOOP("ConfigPage", "Fortify stacks"), G::Skills, K::Count},
    {"traumatized", QT_TRANSLATE_NOOP("ConfigPage", "Enemy has Trauma"), G::Debuffs, K::Flag},
    {"remaining forks", QT_TRANSLATE_NOOP("ConfigPage", "Forks left on hit"), G::Skills, K::Count},
    {"cold pulse hits recently", QT_TRANSLATE_NOOP("ConfigPage", "Cold Pulse hits recently"), G::Skills, K::Count},
    {"double damage hits recently", QT_TRANSLATE_NOOP("ConfigPage", "Double-damage hits recently"), G::Skills, K::Count},
    {"beam reaps per second", QT_TRANSLATE_NOOP("ConfigPage", "Beam Reaps per second"), G::Skills, K::Number},
    {"terra recast interval", QT_TRANSLATE_NOOP("ConfigPage", "Terra recast interval (s)"), G::Skills, K::Number, false, 0.1},
    {"synthetic troop skill cast recently", QT_TRANSLATE_NOOP("ConfigPage", "Cast a Synthetic Troop Skill recently"), G::Skills, K::Flag},
    {"reaped on a fire terra", QT_TRANSLATE_NOOP("ConfigPage", "Enemy Reaped on a Fire Terra"), G::Debuffs, K::Flag},
    {"cast terra at full charges", QT_TRANSLATE_NOOP("ConfigPage", "Recast Terra as soon as its charges are full"), G::Skills, K::Flag},
    {"having bond", QT_TRANSLATE_NOOP("ConfigPage", "Bond"), G::Skills, K::Flag},
    {"stack of bond", QT_TRANSLATE_NOOP("ConfigPage", "Bond stacks"), G::Skills, K::Count},
    {"frost-seal uptime", QT_TRANSLATE_NOOP("ConfigPage", "Frost Seal uptime (0-1)"), G::Skills, K::Number, false, 0.1},
    {"enhanced by obliterate", QT_TRANSLATE_NOOP("ConfigPage", "Enhanced by Obliterate"), G::Skills, K::Flag},
    {"sentries", QT_TRANSLATE_NOOP("ConfigPage", "Sentries"), G::Skills, K::Count},
    {"sentries per cast", QT_TRANSLATE_NOOP("ConfigPage", "Sentries per cast"), G::Skills, K::Count},
    {"remnant stacks", QT_TRANSLATE_NOOP("ConfigPage", "Remnant stacks"), G::Skills, K::Count},
    {"channeling", QT_TRANSLATE_NOOP("ConfigPage", "Channeling a skill"), G::Skills, K::Flag},
    {"channeled stacks", QT_TRANSLATE_NOOP("ConfigPage", "Channeled stacks"), G::Skills, K::Count},
    {"troops summoned", QT_TRANSLATE_NOOP("ConfigPage", "Troops summoned"), G::Skills, K::Count},
    {"minions on the field", QT_TRANSLATE_NOOP("ConfigPage", "Minions on the field"), G::Skills, K::Count},
    {"savage growth extra", QT_TRANSLATE_NOOP("ConfigPage", "Savage Growth extra stacks"), G::Skills, K::Count},
    {"two attributes equal", QT_TRANSLATE_NOOP("ConfigPage", "Two attributes equal"), G::Values, K::Count, true},
    {"unfired bolts", QT_TRANSLATE_NOOP("ConfigPage", "Unfired bolts"), G::Skills, K::Count, true},
    {"additional beams", QT_TRANSLATE_NOOP("ConfigPage", "Additional Beams"), G::Skills, K::Count, true},
    {"jumps", QT_TRANSLATE_NOOP("ConfigPage", "Jumps"), G::Skills, K::Count, true},
    {"spirit magus stage", QT_TRANSLATE_NOOP("ConfigPage", "Spirit Magus stage"), G::Skills, K::Count, true},
    {"max sentry quantity", QT_TRANSLATE_NOOP("ConfigPage", "Max Sentry Quantity"), G::Skills, K::Count, true},
    {"max sentry quantity bonus", QT_TRANSLATE_NOOP("ConfigPage", "Max Sentry Quantity bonus"), G::Skills, K::Count, true},
    {"sentries with follower", QT_TRANSLATE_NOOP("ConfigPage", "Sentries with your follower's"), G::Skills, K::Count, true},
    {"projectile amplification", QT_TRANSLATE_NOOP("ConfigPage", "Projectile Amplification stacks"), G::Skills, K::Count},
    {"aura stack uses", QT_TRANSLATE_NOOP("ConfigPage", "Aura stack uses per second"), G::Skills, K::Number, true},
    {"overload up", QT_TRANSLATE_NOOP("ConfigPage", "Overload (0 down, 1 up, 2 a troop's first)"), G::Skills, K::Count, true},
    {"dark gate buff up", QT_TRANSLATE_NOOP("ConfigPage", "Dark Gate's support buff (0 down, 1 up)"), G::Skills, K::Count, true},
    {"troop skill casts per second", QT_TRANSLATE_NOOP("ConfigPage", "Troop skill casts per second"), G::Skills, K::Number, true},
    {"other summon skill casts per second", QT_TRANSLATE_NOOP("ConfigPage", "Other Summon casts per second"), G::Skills, K::Number, true},

    // Values the engine works out from the build ("Show all configurations")
    {"armor", QT_TRANSLATE_NOOP("ConfigPage", "Armor"), G::Values, K::Count, true, 100.0},
    {"evasion", QT_TRANSLATE_NOOP("ConfigPage", "Evasion"), G::Values, K::Count, true, 100.0},
    {"max life", QT_TRANSLATE_NOOP("ConfigPage", "Max Life"), G::Values, K::Count, true, 100.0},
    {"max mana", QT_TRANSLATE_NOOP("ConfigPage", "Max Mana"), G::Values, K::Count, true, 100.0},
    {"max energy shield", QT_TRANSLATE_NOOP("ConfigPage", "Max Energy Shield"), G::Values, K::Count, true, 100.0},
    {"strength", QT_TRANSLATE_NOOP("ConfigPage", "Strength"), G::Values, K::Count, true, 10.0},
    {"dexterity", QT_TRANSLATE_NOOP("ConfigPage", "Dexterity"), G::Values, K::Count, true, 10.0},
    {"intelligence", QT_TRANSLATE_NOOP("ConfigPage", "Intelligence"), G::Values, K::Count, true, 10.0},
    {"stats", QT_TRANSLATE_NOOP("ConfigPage", "All attributes"), G::Values, K::Count, true, 10.0},
    {"block ratio", QT_TRANSLATE_NOOP("ConfigPage", "Block Ratio (%)"), G::Values, K::Percent, true},
    {"casts per second", QT_TRANSLATE_NOOP("ConfigPage", "Casts per second"), G::Values, K::Number, true, 0.1},
    {"hits per second", QT_TRANSLATE_NOOP("ConfigPage", "Hits per second"), G::Values, K::Number, true, 0.1},
    {"triggered casts per second", QT_TRANSLATE_NOOP("ConfigPage", "Triggered casts per second"), G::Values, K::Number, true, 0.1},
    {"crit chance", QT_TRANSLATE_NOOP("ConfigPage", "Critical Strike chance (0-1)"), G::Values, K::Number, true, 0.05},
    {"crit rolls per second", QT_TRANSLATE_NOOP("ConfigPage", "Critical Strike rolls per second"), G::Values, K::Number, true, 0.1},
    {"life sealed", QT_TRANSLATE_NOOP("ConfigPage", "Life sealed (%)"), G::Values, K::Percent, true},
    {"mana sealed", QT_TRANSLATE_NOOP("ConfigPage", "Mana sealed (%)"), G::Values, K::Percent, true},
    {"fire resistance", QT_TRANSLATE_NOOP("ConfigPage", "Fire Resistance"), G::Values, K::Percent, true},
    {"cold resistance", QT_TRANSLATE_NOOP("ConfigPage", "Cold Resistance"), G::Values, K::Percent, true},
    {"lightning resistance", QT_TRANSLATE_NOOP("ConfigPage", "Lightning Resistance"), G::Values, K::Percent, true},
    {"erosion resistance", QT_TRANSLATE_NOOP("ConfigPage", "Erosion Resistance"), G::Values, K::Percent, true},
    {"movement speed", QT_TRANSLATE_NOOP("ConfigPage", "Movement Speed (%)"), G::Values, K::Percent, true},
    {"channeled stack bonuses", QT_TRANSLATE_NOOP("ConfigPage", "Channeled stack bonuses"), G::Values, K::Count, true},
    {"projectile penetrations", QT_TRANSLATE_NOOP("ConfigPage", "Projectile Penetrations"), G::Values, K::Count, true},
    {"damage types dealt", QT_TRANSLATE_NOOP("ConfigPage", "Damage types dealt"), G::Values, K::Count, true},
    {"elemental ailment types", QT_TRANSLATE_NOOP("ConfigPage", "Elemental Ailment types"), G::Values, K::Count, true},
    {"types of resistance with identical values", QT_TRANSLATE_NOOP("ConfigPage", "Resistances with the same value"), G::Values, K::Count, true},
    {"types of elemental resistance with identical values", QT_TRANSLATE_NOOP("ConfigPage", "Elemental Resistances with the same value"), G::Values, K::Count, true},
    {"mana consumed per second", QT_TRANSLATE_NOOP("ConfigPage", "Mana consumed per second"), G::Values, K::Number, true},
};

// Situational state the engine works out itself (each pass, each hit, a cycle's parts): editing it would do nothing.
const std::set<std::string, std::less<>> kInternalFlags = {
    "distant",   // from the Position box (setReach, Defence.cpp)
    "dazzling bloom cast", "used a warcry skill in the last 8s", "landed a critical strike or reaped in the last 8s",
    "triggered life regain in the last 8s", "triggered shield regain in the last 8s", "a defensive skill effect is active",
    "cast an elixir skill, an empower skill, and a defensive skill recently", "caused reaping recently",
    "focus blessing active", "tenacity blessing active", "night feather", "blur", "spell aggression", "attack or spell aggression",
    "affected by ailments", "cast by spell burst", "consuming demolisher charge", "agility blessing active", "focus blessing at max",
    "agility blessing at max", "tenacity blessing at max", "focus blessing max highest", "agility blessing max highest",
    "tenacity blessing max highest", "agility equals focus blessing", "divine realm active", "outside divine realm",
    "moving while attacking", "throws bombs", "main hand", "off hand", "crimson tide", "marked", "spectral slash mark",
    "enemy at low life or full life", "focus skill in passive slot", "focus skill in active slot",
    "affected by focus", "affected by origin of spirit magus", "only 1 ring equipped",
    "focus blessing consumed recently", "agility blessing consumed recently", "tenacity blessing consumed recently",
    "blank firing", "burning red", "special ammo consumed", "reloading", "channeling this skill",
    "berserk", "burst skill", "seething spirit", "disarmed",
};
const std::set<std::string, std::less<>> kInternalVars = {
    "spirit magi growth", "sealed mana points", "total skill area bonus", "frostbite rating above 100",
    "stacks", "forked small fireballs", "ice storm seconds", "your hits in the last 2 s", "activated tangles", "ailment types", "ailment types without freeze", "ailment or crowd control types", "tenacity and agility blessing", "projectile speed", "attack or spell block chance", "spell block chance", "affliction effect",
    "cooldown recovery speed", "skill effect duration", "sealed mana compensation", "skill effect duration scale",
    "knockback distance", "additional max channeled stacks", "seconds channeling", "excess min channeled stacks", "explosions recently",
    "energy", "energy spent", "remaining energy", "own projectile quantity",
    "heat up stacks", "special ammo consumed", "rage", "night feather", "purgatory seconds", "ill omen stacks", "holy domain up",
    "frostfire rampage up", "frostfire radiance", "affliction on the enemy", "incisive uptime", "mechanical part recently uptime",
    "dark gate recently uptime", "ultimates used recently", "own ultimates in the last 6 s", "synthetic troops in map", "movement speed of base",
    "links under the maximum", "legendary medium talents allocated", "minion skill area", "spell skill level bonus", "all skills level bonus",
    "non-exclusive support skill equipped",
    "closeness to the enemy", "minion blink metres", "enemies defeated a focus strike",
    "follower arcane circle interval", "follower mystic spread chance", "follower spell burst",
};

const std::map<std::string, const Row*, std::less<>>& table() {
    static const auto rows = [] {
        std::map<std::string, const Row*, std::less<>> m;
        for (const Row& r : kRows) m.emplace(r.name, &r);
        return m;
    }();
    return rows;
}

bool has(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }

// A name the table lacks: worded from the name ("used a fire skill recently" -> "Used a fire skill recently") and
// put in the box its words point to.
ConfigEntry fromName(const std::string& name, bool isFlag) {
    ConfigEntry e;
    e.kind = isFlag ? K::Flag : K::Count;
    QString label = QString::fromStdString(name);
    if (name.starts_with("exclude ")) {
        label = "Leave " + label.mid(8) + " out of the DPS";
        e.group = G::Skills;
    } else if (has(name, "uptime")) {
        e.group = G::Skills;
        e.kind = K::Number;   // a share of the time, 0-1
        e.step = 0.1;
        label += " (0-1)";
    } else if (has(name, "enemy") || has(name, "enemies") || has(name, "dummy")) {
        e.group = G::Enemy;
    } else if (has(name, "recently") || has(name, "you ") || name.starts_with("you")) {
        e.group = G::Combat;
    } else if (has(name, "stacks") || has(name, "follower") || has(name, "troop") || has(name, "magus")) {
        e.group = G::Skills;
    }
    if (!label.isEmpty()) label[0] = label[0].toUpper();
    e.label = label;
    return e;
}

} // namespace

QString configGroupTitle(ConfigGroup group) {
    switch (group) {
        case G::General: return ConfigPage::tr("General");
        case G::Combat:  return ConfigPage::tr("You, in combat");
        case G::Enemy:   return ConfigPage::tr("Enemy");
        case G::Debuffs: return ConfigPage::tr("Enemy debuffs");
        case G::Skills:  return ConfigPage::tr("Skills and hero");
        case G::Values:  return ConfigPage::tr("Worked out from the build");
    }
    return {};
}

ConfigEntry describeConfig(const std::string& name, bool isFlag) {
    if (const auto it = table().find(name); it != table().end()) {
        const Row& r = *it->second;
        return {QString::fromUtf8(r.label), r.group, r.kind, r.advanced, r.step, true, static_cast<int>(&r - kRows)};
    }
    return fromName(name, isFlag);
}

std::vector<std::string> configNames() {
    std::vector<std::string> out;
    for (const auto& [name, row] : table()) out.push_back(name);
    return out;
}

bool configNameIsInternal(const std::string& name, bool isFlag) {
    return isFlag ? kInternalFlags.contains(name) : kInternalVars.contains(name);
}
