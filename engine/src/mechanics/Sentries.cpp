// Sentries and Demolisher Charge.
// Steps of CalcContext::run (SkillDps.cpp), in its order; CalcContext.h holds what they share.

#include "CalcContext.h"
#include "NoInline.h"
#include "SkillUse.h"

#include <array>
#include <limits>

namespace tob::calc {

// Demolisher Charge (tlidb manual, owner 2026-10-27): a charge restores in `restore` seconds, counted only while the
// skill has none. Each cycle (a cast, or a channel and its release) can consume one at its start; a release-checked
// channel that found none at its start checks again when released. Share of cycles that consume a charge.
// `gainEvery` > 0: a charge also comes every that many seconds from elsewhere (Formation Breaker's Sentry casts), wasted
// while one is held.
double demolisherShare(double restore, double cycle, bool checkAtRelease, double gainEvery) {
    if (restore <= 0.0) return 1.0;
    if (cycle <= 0.0) return 0.0;
    // Counted after a warm-up, so the charge the fight starts with does not count.
    constexpr int kWarmup = 1000, kCycles = 12000;
    double readyAt = 0.0, lastUse = -1.0;
    int used = 0;
    for (int k = 0; k < kWarmup + kCycles; ++k) {
        const double start = k * cycle;
        bool consumed = false;
        const bool gained = gainEvery > 0.0 && std::floor(start / gainEvery + 1e-9) * gainEvery > lastUse + 1e-9;
        if (start >= readyAt - 1e-9 || gained) {
            readyAt = start + restore;
            lastUse = start;
            consumed = true;
        } else if (checkAtRelease && start + cycle >= readyAt - 1e-9) {
            readyAt = start + cycle + restore;
            lastUse = start + cycle;
            consumed = true;
        }
        if (consumed && k >= kWarmup) ++used;
    }
    return static_cast<double>(used) / kCycles;
}

// "Demolisher Charge's Restoration Speed is set to 150% of the default value" replaces every other line (owner, 2026-11-06).
// Savage Charge: Infuriate (owner, 2026-12-08, his sheet: 200% of +52% Attack Speed read +104% Restoration Speed, the
// skill's own +100% additional Attack Speed left out): that share of the increased Attack Speed, as increased Restoration.
double CalcContext::demolisherSpeed() {
    const double fixed = base("DemolisherRestoreFixed");
    const double fromSpeed = base("AttackSpeedToDemolisher") / 100.0 * db.sum(ModType::Increased, {"AttackSpeed", "Speed"}, ctx);
    return fixed > 0.0 ? fixed / 100.0
                       : (1.0 + (db.sum(ModType::Increased, {"DemolisherRestorationSpeed"}, ctx) + fromSpeed) / 100.0) *
                             db.more({"DemolisherRestorationSpeed"}, ctx);
}

// Sentries (tlidb Sentry manual, owner 2026-10-30): the main skill's Sentries cast on their own, all of them up on
// the dummy at once: the card's base quantity + Max Sentry Quantity, at most 4 (like Tangles). Each casts at Cast
// Frequency, worked out like Attack or Cast Speed, which do not count: only Co-resonance's "Cast Speed bonus and
// 50% of additional bonus are also applied to Spell Sentries' Cast Frequency" carries all of the increased bonus and
// that share of the additional one.
void CalcContext::sentryCounts() {
    sentry = (s.tags & bit(SkillTag::Sentry)) && (s.sentry.interval > 0.0 || s.sentry.weaponSpeed);
    // Lone Vanguard caps how many its skill deploys ("can only deploy 1 Sentry"); its "for every +1 Max Sentry Quantity"
    // counts the card's quantity and the bonuses (ASSUMED: not capped at 4).
    const double maxSentryQuantity = std::max(1.0, s.sentry.baseQuantity) + base("MaxSentryQuantity");
    const Mod* sentryLimit = db.findOverride("SentryLimit", ctx);
    sentries =
        sentry ? std::clamp(maxSentryQuantity, 1.0, sentryLimit ? std::max(1.0, sentryLimit->value) : kMaxSentries) : 0.0;
    // Counts lines read: "for every 1 Sentry(ies) deployed by this skill" / "nearby Sentry" (the Sentries up), "for
    // every +1 to Max Sentry Quantity" (the bonus), "for every 1 Deployable Sentry Quantity Each Time" (placed per cast).
    // "Non-Sentry Active Skill damage" lines need the main skill not to be one.
    if (!cfg.var("sentries")) cfg.vars["sentries"] = sentries;
    if (!cfg.var("max sentry quantity bonus")) cfg.vars["max sentry quantity bonus"] = base("MaxSentryQuantity");
    if (!cfg.var("max sentry quantity")) cfg.vars["max sentry quantity"] = maxSentryQuantity;
    if (!cfg.var("sentries per cast")) cfg.vars["sentries per cast"] = 1.0 + base("SentriesPerCast");
    // Origin Tartarus's Bond of Archery: "for each Sentry you and your Followers have": yours and its one.
    if (!cfg.var("sentries with follower")) cfg.vars["sentries with follower"] = sentries + 1.0;
}

// Something places the Sentries: you, or an Activation Medium or another trigger, which casts only the skill that places
// them (owner, 2026-10-30: they are all up on the dummy and attack on their own).
bool CalcContext::sentriesPlaced() const {
    if (!sentry) return false;
    if (const auto rate = build.config.var("triggered casts per second")) return *rate > 0.0;
    return !s.neverByHand || !s.medium.empty();
}

// The same for a skill only a trigger casts, `rate` times a second: those casts are what places them.
bool CalcContext::sentriesPlacedBy(double rate) {
    if (!sentriesPlaced()) return false;
    r.sentryPlacementsPerSecond = std::min(kMaxActionsPerSecond, rate);
    r.breakdown.add("Speed", std::format("Its trigger places the Sentries {:.3g} times a second; they attack on their own", rate));
    return true;
}

// A trigger that casts the skill every N s (Rhythm) places new Sentries whether or not the old ones are done, and at the Max
// Sentry Quantity each new one replaces the oldest (owner, 2026-12-26), so a Sentry stands for quantity / placed a cast x N s, at
// most its duration, the first part of it its Start Time and its first swing. Cast any other way they are kept up for their whole duration
// (owner, the same day): none returned.
std::optional<CalcContext::SentryTurn> CalcContext::sentryTurn() {
    const auto rate = build.config.var("triggered casts per second");
    if (!sentry || !rate || *rate <= 0.0) return std::nullopt;
    const double placed = std::clamp(cfg.varOr("sentries per cast", 1.0), 1.0, sentries) * *rate;
    SentryTurn turn;
    turn.seconds = sentries / placed;
    if (s.sentry.duration > 0.0)
        turn.seconds = std::min(turn.seconds, s.sentry.duration * (1.0 + db.sum(ModType::Increased, {"SkillEffectDuration"}, ctx) / 100.0) *
                                                  db.more({"SkillEffectDuration"}, ctx));
    const double start = constants::kSentryFirstAttackSeconds + constants::kSentryStartSeconds * std::max(0.0, db.more({"SentryStartTime"}, ctx));
    turn.active = std::max(0.0, turn.seconds - start);
    turn.perSecond = placed;
    r.breakdown.add("Speed", std::format("Its trigger replaces each Sentry after {:.3g} s, {:.3g} s of it before its first attack", turn.seconds,
                                         std::min(start, turn.seconds)));
    return turn;
}

// The attacks of one Sentry in its time, `every` s apart.
static double attacksWithin(double active, double every) {
    return active > 0.0 && every > 0.0 ? std::floor(active / every - 1e-9) + 1.0 : 0.0;
}

// An Attack Sentry's chains when a trigger keeps replacing it: they start one after another once it has started, and the last
// is cut short when it goes. What it gets done is turned into the average chain the later steps read (msDamage, msTime, ...).
// `attack`: the damage multiplier at a Multistrike Count, given the chain's last count.
TOB_NOINLINE void CalcContext::replacedSentryChains(const std::function<double(double, double)>& attack, double wait) {
    const auto turn = sentryTurn();
    if (!turn || r.castsPerSecond <= 0.0) return;
    const double single = sentries / r.castsPerSecond;   // s, an attack outside Multistrike
    double attacks = 0.0, damage = 0.0, atMax = 0.0, chains = 0.0;
    if (msChance <= 0.0) {
        attacks = chains = damage = atMax = attacksWithin(turn->active, single);
    } else {
        const double initial = std::max(0.0, std::floor(base("MultistrikeInitialCount")));
        const std::array<std::pair<double, double>, 2> lengths{{{msFull + 1.0, 1.0 - msExtraChance}, {msFull + 2.0, msExtraChance}}};
        std::array<double, 2> period{};
        for (std::size_t i = 0; i < 2; ++i) period[i] = std::max(single * (1.0 + multistrikeChainTime(lengths[i].first)), wait);
        // chance[a]: of having done `a` short chains among the `n` done so far.
        std::vector<double> chance{1.0};
        for (std::size_t n = 0; static_cast<double>(n) * std::min(period[0], period[1]) < turn->active; ++n) {
            std::vector<double> next(n + 2, 0.0);
            for (std::size_t a = 0; a <= n; ++a) {
                const double at = static_cast<double>(a) * period[0] + static_cast<double>(n - a) * period[1];
                if (chance[a] <= 0.0 || at >= turn->active - 1e-9) continue;
                for (std::size_t i = 0; i < 2; ++i) {
                    const double p = chance[a] * lengths[i].second;
                    if (p <= 0.0) continue;
                    const double last = chainLastCount(lengths[i].first);
                    chains += p;
                    for (double k = 0; k < lengths[i].first; ++k) {
                        if (at + (k < 1 ? 0.0 : single * (1.0 + multistrikeChainTime(k))) >= turn->active - 1e-9) break;
                        const double count = std::min(k + initial, last), worth = attack(count, last);
                        attacks += p;
                        damage += p * worth;
                        if (count == last) atMax += p * worth;
                    }
                    next[a + (i == 0 ? 1 : 0)] += p;
                }
            }
            chance = std::move(next);
        }
    }
    r.breakdown.add("Multistrike", std::format("each Sentry attacks {:.2f} times before it is replaced", attacks));
    if (chains <= 0.0) {   // replaced before it has started
        msTime = std::numeric_limits<double>::infinity();
        return;
    }
    msDamage = damage / chains;
    msAtMax = atMax / chains;
    r.multistrikeAttacks = attacks / chains;
    msTime = r.castsPerSecond / (turn->perSecond * chains);
}

double CalcContext::sentryFrequency(const EvalContext& c, double speedInc, double speedMore) {
    const char* carry = (s.tags & bit(SkillTag::Attack)) ? "AttackSpeedToSentryFrequency" : "CastSpeedToSentryFrequency";
    const double share = db.sum(ModType::Base, {carry}, c) / 100.0;
    const double incShare = share > 0.0 ? 1.0 : 0.0;
    return (1.0 + (db.sum(ModType::Increased, {"SentryCastFrequency"}, c) + incShare * speedInc) / 100.0) *
           db.more({"SentryCastFrequency"}, c) * (1.0 + share * (speedMore - 1.0));
}

// Formation Breaker: "Gains Demolisher Charge when using Sentry Skills. Interval: 0.25s": a use is your cast that places
// a Sentry, not the Sentries' attacks (owner, 2026-12-05; it replaces the 2026-10-30 reading), so a charge comes on each
// placement, at most one an interval (shortened by Restoration Speed), and the Sentries' casts consume them, taking the
// "when Demolisher Charge is consumed" bonuses. ASSUMED: you keep placing Sentries at your Cast Speed; the Sentries share
// the one charge; an Attack Sentry gains on its Sentries' casts as before. The factor on
// a hit's average damage.
TOB_NOINLINE double CalcContext::sentryDemolisher(double castRate) {
    const double every = base("SentryDemolisherInterval");
    if (!sentry || every <= 0.0 || castRate <= 0.0 || !skillUsed(s)) return 1.0;   // triggered Sentries are not used
    const double restore = every / demolisherSpeed();
    const double placements = !s.sentry.weaponSpeed && r.sentryPlacementsPerSecond > 0.0 ? r.sentryPlacementsPerSecond : castRate;
    const double share = std::min(1.0, std::min(placements, 1.0 / restore) / castRate);
    Config demoCfg = cfg;
    demoCfg.flags["consuming demolisher charge"] = true;
    EvalContext demoCtx = ctx;
    demoCtx.config = &demoCfg;
    const double scale = (1.0 + db.sum(ModType::Increased, {"Damage", "HitDamage"}, demoCtx) / 100.0) /
                         (1.0 + db.sum(ModType::Increased, {"Damage", "HitDamage"}, ctx) / 100.0) *
                         db.more({"Damage", "HitDamage"}, demoCtx) / db.more({"Damage", "HitDamage"}, ctx);
    r.breakdown.add("DPS", std::format("Demolisher Charge from placing Sentries ({:.3g} a second, at most one every {:.2f} s): "
                                       "{:.0f}% of the Sentries' casts consume it, x{:.3f}", placements, restore, share * 100.0, scale));
    return 1.0 - share + share * scale;
}

// Spell Sentries: each casts every sentry.interval s, sped up by Cast Frequency.
void CalcContext::spellSentries() {
    if (sentry && !s.sentry.weaponSpeed) {
        const double frequency = sentryFrequency(ctx, castInc, castMore);
        r.sentryPlacementsPerSecond = r.castsPerSecond;   // your casts that place them, at your Cast Speed
        const double rate = std::min(kMaxActionsPerSecond, frequency / s.sentry.interval);
        r.castsPerSecond = sentries * rate;
        if (const auto turn = sentryTurn()) r.castsPerSecond = turn->perSecond * attacksWithin(turn->active, 1.0 / rate);
        r.breakdown.add("Speed", std::format("{:g} Sentries, each casting every {:g} s at x{:.3f} Cast Frequency: {:.3g} casts per "
                                             "second", sentries, s.sentry.interval, frequency, r.castsPerSecond));
    }
}

} // namespace tob::calc
