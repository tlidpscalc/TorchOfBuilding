// Hits taken over time, with Injury Buffer and recovery (tob/HitSurvival.h).
//
// Injury Buffer (tlidb Injury Buffer; owner's in-game test, 2026-12-22):
// - That % of each Hit Damage taken is not deducted at once but over the next 4 s (tlidb), every 0.5 s (owner). It changes
//   neither the hit nor its size (tlidb), so it splits what is left after mitigation.
// - Sources add, up to 80% (owner: 20% and 5% are 25%). Each hit has its own 4 s, and the delayed part can kill (owner).
// - It is not damage (tlidb), so it does not hold back Energy Shield's charge (tlidb Shield).
// ASSUMED: the 8 deductions are equal, the first 0.5 s after the hit, and leave the pool as the hit does (Mana taken
// before Life, then Energy Shield, then Life).
//
// Recovery meanwhile: Life Regeneration; Energy Shield's base charge, 20% of its max a second from 2 s after the last hit
// (tlidb Shield), sped up and brought forward by Charge Speed and Charge Interval lines, the ones per Energy Shield owned by
// what is left (Defences::shieldCharge); Regain and its Restoration Over Time, once an interval.
// ASSUMED: you keep hitting, so Regain comes every interval, the first one interval after the first hit.
// ASSUMED (tlidb gives no rules): a hit stops the charge and the interval starts over; a line that starts it at once skips
// the interval; something the build does "every X s" first happens X s after the first hit; Low Energy Shield is under
// 35%, as Low Life is.
// "Cannot be interrupted" protects only a charge that is already running, for the time its line gives from the start,
// whether the charge started by itself or was made to (owner, 2026-12-25).
// Over many hits Evade, Block, Avoid and Deflection make each one smaller, as they do on average (Defences::averagedHits; owner,
// 2027-01-02); one alone lands in full, so many are never said to be survived at a size that one is not. ASSUMED: each still counts as a
// hit, for the charge it stops and what it sets off. A Barrier
// (Defences::withBarrier) absorbs its share before Injury Buffer splits the rest, once for the whole fight (ASSUMED) but for one gained by itself; Stoneskin
// before it, renewed by each cast.
//
// Stasis Vault (I See No Doomsday Today, tlidb: "70% of Hit Damage taken is not settled immediately, but is settled as 50% of that
// damage after 4 s"): up as in the DPS, the whole fight unless the Config says not (owner, 2026-12-10). ASSUMED: it holds its share of what Stoneskin and a
// Barrier leave, Injury Buffer splits the rest, and what is settled is taken at once then, not split again.
//
// A hit that would kill you (Defences::fatalSaves; tlidb: Fatal Damage is "the instance of damage that defeats the target"):
// Spacetime Inversion fills every pool and clears the held hits, Ajax (Iron Curtain) fills Life and halves the damage for 5 s.
// ASSUMED: you live, what is left of that hit is gone, and it comes again once its interval is over. Only over many hits:
// against one hit it would make every hit survivable. Only certain ones: no dice are rolled here, as for the enemy's
// crits (owner, 2026-12-22), so Determined's 50% is shown and not played.
// Indomitable leaves 1 Life and gives Temporary Life of all of Max Life, lost again evenly over 4 s (ASSUMED: every 0.1 s).
// The Brave's Dirge: less damage from the moment Low Life is left.
//
// Restores (Defences::restores): those that come by themselves or from what you do, each at its own pace; when a hit lands,
// those "when taking Hit Damage", on a Severe Injury (over half of Max Life and Energy Shield at once, tlidb) and on Block;
// those at Low Life (under 35%, tlidb) as you get there. Missing Life counts sealed Life (tlidb Life Regain). ASSUMED: a
// Block's comes in the Block Chance's share at each hit, and "starts to Charge when Blocking" needs every hit blocked;
// restores of a % are of Max Life, and Missing Life is the same for them as for Regain. Mana comes back evenly, what it
// gains a second less what your skills and lines spend, if any is over (owner, 2027-01-02), Mana Tonics at their average (ASSUMED).
//
// Your own costs (Defences::losses), over many hits only: Life and Energy Shield lost are not damage, so they leave Energy Shield's
// charge alone, and never take the last point of Life (as in mechanics/LifeSwing.cpp). True Damage you take from your own lines is
// damage: Energy Shield first, it stops the charge, and it can kill. ASSUMED: "per second" ones come once a second.
//
// Restoration Skills (Defences::restorationSkills), over many hits only: by hand you use one at Low Life, a trigger on its own
// condition, whatever your Life (owner, 2026-12-25): what casts whenever a charge is there wastes it at full Life, so it has used
// them all before the first hit. A heal ends at full Life (tlidb); while one is under way Mediums Life and
// Rejuvenation are disabled (tlidb), and you use no other by hand.
// ASSUMED: by hand at once; one charge fills at a time; casting a skill again starts its heal anew, and different skills' heals add up.
#include "tob/HitSurvival.h"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <vector>

namespace tob {
namespace {
constexpr int kStepsPerSecond = 100;
constexpr int kBufferTickSteps = kStepsPerSecond / 2, kBufferTicks = 8;   // every 0.5 s for 4 s
constexpr int kRestorationTickSteps = kStepsPerSecond / 10;               // Defences::regainRestorationSeconds
constexpr double kChargeDelaySeconds = 2.0, kChargeShare = 0.2, kLowShield = 0.35;
constexpr double kLowLife = 0.35, kFullLife = 0.95, kSevereInjury = 0.5;   // tlidb Low Life, Full Life, Severe Injury

int toSteps(double seconds) { return std::max(1, static_cast<int>(std::lround(seconds * kStepsPerSecond))); }

// Equal parts, one every `every` steps from `next` on.
struct Parts {
    double each;
    int left, next, every;
};

double due(std::vector<Parts>& parts, int step) {
    double sum = 0.0;
    for (Parts& p : parts)
        if (p.left > 0 && p.next == step) {
            sum += p.each;
            p.next += p.every;
            --p.left;
        }
    std::erase_if(parts, [](const Parts& p) { return p.left <= 0; });
    return sum;
}

// The share of the hits you block, the lower of the Attack and Spell Block Chance: the hits are not said to be either.
double blockChance(const Defences& d) {
    const auto chance = [](double percent, bool lucky) {
        const double miss = 1.0 - percent / 100.0;
        return 1.0 - (lucky ? miss * miss : miss);
    };
    return std::min(chance(d.attackBlock, d.attackBlockLucky), chance(d.spellBlock, d.spellBlockLucky));
}

class Fight {
    using On = RestorationTrigger::On;
    // The charges of a Restoration Skill.
    // `aided`: the step from which a Severe Injury charges it again, `share`: what those gave of the next charge.
    struct Stock { int charges, next, ready, aided; double share; };   // next: the step the next charge comes at, 0 when full or never; ready: castable from it

public:
    Fight(const Defences& d, bool saves)
        : d_(d), saves_(saves), topLife_(std::max(0.0, d.unsealedLife - d.temporaryLife)), topShield_(std::max(0.0, d.maxEnergyShield)), life_(std::max(0.0, topLife_ - d.lostAtFull(Defences::Loss::Pool::Life) * d.maxLife)),
          shield_(topShield_ * (1.0 - d.lostAtFull(Defences::Loss::Pool::Shield))), mana_(std::max(0.0, d.unsealedMana)),
          chargeDelay_(static_cast<int>(std::lround(kChargeDelaySeconds * d.energyShieldChargeIntervalMultiplier * kStepsPerSecond))),
          chargeStarts_(d.shieldCharge.startEvery > 0.0 ? toSteps(d.shieldCharge.startEvery) : 0),
          maxLife_(std::max(0.0, d.maxLife - d.temporaryLife)), blocks_(blockChance(d)), barrier_(d.barrierShield), stoneskin_(d.stoneskin), bulwark_(d.bulwark), ready_(d.restores.size(), 0), saveReady_(d.fatalSaves.size(), 0),
          fullReady_(d.losses.size(), 0) {
        for (const Defences::RestorationSkill& s : d.restorationSkills)
            stock_.push_back(s.on == On::Ready ? Stock{0, s.every > 0.0 ? toSteps(s.every) : 0, toSteps(s.cooldown), 0, 0.0} : Stock{static_cast<int>(s.charges), 0, 0, 0, 0.0});
    }

    std::optional<double> run(double hit, int every, int hits) {
        const int last = (hits - 1) * every;
        const int lifeRegain = toSteps(regainSeconds(d_.lifeRegainInterval)), shieldRegain = toSteps(regainSeconds(d_.shieldRegainInterval));
        const int tail = std::max(kBufferTickSteps * kBufferTicks, d_.held > 0.0 ? toSteps(d_.heldSeconds) : 0);
        for (int step = 0; step <= last + tail; ++step) {
            if (step > 0) recover(step);
            take(due(delayed_, step) + due(held_, step), step);
            if (step <= last && (step == 0 || step % every == 0)) land(hit, step);
            if (life_ <= 0.0 && !saved(step)) return static_cast<double>(step) / kStepsPerSecond;
            if (life_ < kLowLife * maxLife_) {
                react("Low", step);
                low_ = life_ < kLowLife * maxLife_;
            }
            if (saves_) drink(step);
            if (step > 0 && step % lifeRegain == 0 && life_ < d_.lifeRegainBelow / 100.0 * maxLife_)
                regain(life_, topLife_, missingLife() + (d_.lifeRegainFromShield ? missingShield() : 0.0), d_.lifeRegain,
                       d_.lifeRegainAsRestoration, restoringLife_, step);
            if (step > 0 && step % shieldRegain == 0)
                regain(shield_, topShield_, missingShield() + (d_.shieldRegainFromLife ? missingLife() : 0.0), d_.shieldRegain,
                       d_.shieldRegainAsRestoration, restoringShield_, step);
        }
        return std::nullopt;
    }

private:
    void land(double hit, int step) {
        const auto absorb = [&hit](double& shield, double share) {
            const double absorbed = std::min(shield, hit * share);
            shield -= absorbed;
            hit -= absorbed;
        };
        if (saves_) hit *= d_.averagedHits;
        absorb(stoneskin_, d_.stoneskinAbsorption);
        if (const bool up = barrier_ > 0.0; up) {
            absorb(barrier_, d_.barrierAbsorption);
            if (d_.barrierBreaks > 0.0 && shield_ < d_.barrierBreaksBelow && ++barrierHits_ >= d_.barrierBreaks) barrier_ = 0.0;
        }
        for (const Healing& h : healing_) hit *= 1.0 + h.skill->moreTaken / 100.0;
        if (step < lessUntil_) hit *= less_;
        if (const double vault = hit * d_.held; vault > 0.0) {
            held_.push_back({vault * d_.heldTaken, 1, step + toSteps(d_.heldSeconds), 1});
            hit -= vault;
        }
        const double held = hit * d_.injuryBuffer / 100.0;
        if (charging_ && !firm(step)) charging_ = false;
        take(hit - held, step);
        if (held > 0.0) delayed_.push_back({held / kBufferTicks, kBufferTicks, step + kBufferTickSteps, kBufferTickSteps});
        lastHit_ = step;
        if (life_ <= 0.0) return;
        react("HitTaken", step);
        if (hit - held > kSevereInjury * (maxLife_ + topShield_)) {
            react("Severe", step);
            severe_ = step;
        }
        if (blocks_ <= 0.0) return;
        react("Block", step, blocks_);
        if (!d_.cannotRestoreLife) life_ = std::min(topLife_, life_ + blocks_ * d_.missingPoolsRestoreOnBlock / 100.0 * (topLife_ - life_));
        shield_ += blocks_ * d_.missingPoolsRestoreOnBlock / 100.0 * missingShield();
        if (d_.shieldCharge.startsOnBlock && blocks_ >= 1.0) startCharge(step);
        // Arcane Shield's Secondary Physical Damage, the Block Chance's share of it. ASSUMED: lowered as a Physical hit is.
        if (!saves_) return;
        for (const Defences::Loss& l : d_.losses)
            if (l.need == "Block" && l.of == Defences::Loss::Of::Flat) take(l.amount * blocks_ * d_.physicalEhp.taken, step);
    }
    // The pool's order (Defences::ehpPool): Mana's share while it lasts, then Energy Shield but for what bypasses it.
    void take(double amount, int step) {
        if (amount <= 0.0) return;
        const double absorbed = std::min(bulwark_, amount);   // Bulwark first, all of it (Defence.cpp)
        bulwark_ -= absorbed;
        amount -= absorbed;
        const double extra = std::min(temporary_, amount);   // Temporary Life goes before the rest (tlidb Life)
        temporary_ -= extra;
        amount -= extra;
        const double low = kLowShield * topShield_;
        const bool wasLow = shield_ < low;
        const double fromMana = std::min(mana_, amount * d_.manaBeforeLife);
        mana_ -= fromMana;
        amount -= fromMana;
        const double fromShield = std::min(shield_, amount * (1.0 - d_.energyShieldBypass));
        shield_ -= fromShield;
        life_ -= amount - fromShield;
        if (d_.shieldCharge.startsOnLow && !wasLow && shield_ < low) startCharge(step);
    }
    // Whether something keeps you alive now that your Life is gone.
    bool saved(int step) {
        if (!saves_) return false;
        for (std::size_t i = 0; i < d_.fatalSaves.size(); ++i) {
            const Defences::FatalSave& s = d_.fatalSaves[i];
            if (s.chance < 100.0 || step < saveReady_[i]) continue;
            saveReady_[i] = step + toSteps(s.interval);
            life_ = std::min(topLife_, s.restores > 0.0 ? s.restores / 100.0 * maxLife_ : 1.0);
            if (s.everything) {
                shield_ = topShield_;
                mana_ = std::max(0.0, d_.unsealedMana - d_.temporaryMana);
                held_.clear();
            }
            if (s.takenLess > 0.0) takeLess(s.takenLess, s.seconds, step);
            if (s.temporary > 0.0) {   // Indomitable: as much is lost again, in equal parts
                const int ticks = std::max(1, toSteps(s.lostOver) / kRestorationTickSteps);
                temporary_ += s.temporary / 100.0 * maxLife_;
                losing_.push_back({s.temporary / 100.0 * maxLife_ / ticks, ticks, step + kRestorationTickSteps, kRestorationTickSteps});
            }
            return true;
        }
        return false;
    }
    // The Restoration Skills: charges coming back, the heal under way, and the next one.
    void drink(int step) {
        for (std::size_t i = 0; i < stock_.size(); ++i)
            if (stock_[i].next > 0 && step >= stock_[i].next) {
                ++stock_[i].charges;
                stock_[i].next = stock_[i].charges < static_cast<int>(d_.restorationSkills[i].charges) ? step + toSteps(d_.restorationSkills[i].every) : 0;
            }
        if (severe_ == step)
            for (std::size_t i = 0; i < stock_.size(); ++i) aid(stock_[i], d_.restorationSkills[i], step);
        bool active = !healing_.empty();
        for (const Healing& h : healing_) life_ = std::min(topLife_, life_ + h.each);
        std::erase_if(healing_, [&](const Healing& h) { return step >= h.until || (life_ >= topLife_ && !h.skill->sticky); });
        if (d_.cannotRestoreLife) return;
        for (std::size_t i = 0; i < stock_.size(); ++i) {
            const Defences::RestorationSkill& s = d_.restorationSkills[i];
            if (stock_[i].charges <= 0 || step < stock_[i].ready || !wanted(s, step, active)) continue;
            --stock_[i].charges;
            stock_[i].ready = s.cooldown > 0.0 ? step + toSteps(s.cooldown) : 0;
            if (stock_[i].next == 0 && s.every > 0.0) stock_[i].next = step + toSteps(s.every);
            active = true;
            const double amount = s.life * (life_ < kLowLife * maxLife_ ? s.atLowLife : 1.0);
            if (s.seconds <= 0.0) {
                life_ = std::min(topLife_, life_ + amount);
                continue;
            }
            std::erase_if(healing_, [&](const Healing& h) { return h.skill == &s; });
            if (life_ < topLife_ || s.sticky) healing_.push_back({&s, amount / toSteps(s.seconds), step + toSteps(s.seconds)});
        }
    }
    // Emergency Aid: a Severe Injury's Charging Progress. ASSUMED: none is kept with all the charges there.
    static void aid(Stock& stock, const Defences::RestorationSkill& s, int step) {
        if (s.severeCharge <= 0.0 || step < stock.aided) return;
        stock.aided = step + (s.severeEvery > 0.0 ? toSteps(s.severeEvery) : 1);
        for (stock.share += s.severeCharge; stock.share >= 1.0 && stock.charges < static_cast<int>(s.charges); stock.share -= 1.0) ++stock.charges;
        if (stock.charges >= static_cast<int>(s.charges)) stock.share = stock.next = 0;
    }
    // Whether what casts the skill does so now; `active`: a Restoration Skill is.
    bool wanted(const Defences::RestorationSkill& s, int step, bool active) const {
        switch (s.on) {
            case On::Life: return !active && life_ < std::min(topLife_, s.below / 100.0 * maxLife_);
            case On::Shield: return shield_ < s.below / 100.0 * topShield_;
            case On::Severe: return severe_ == step;
            case On::Ready: return true;
        }
        return false;
    }
    void takeLess(double percent, double seconds, int step) {
        const double less = 1.0 - percent / 100.0;
        less_ = step < lessUntil_ ? std::min(less_, less) : less;
        lessUntil_ = std::max(lessUntil_, step + toSteps(seconds));
    }
    // What your own skills and lines take.
    void pay(int step) {
        using Loss = Defences::Loss;
        for (std::size_t i = 0; i < d_.losses.size(); ++i) {
            const Loss& l = d_.losses[i];
            if (l.need == "Full") {   // Magister's Dirge; Strange Snow at Full Life
                const bool life = l.pool == Loss::Pool::Life;
                if (step < fullReady_[i] || (life ? life_ < kFullLife * maxLife_ : topShield_ <= 0.0 || shield_ < topShield_)) continue;
                fullReady_[i] = step + (l.interval > 0.0 ? toSteps(l.interval) : 1);
                double& left = life ? life_ : shield_;
                left = std::max(life ? 1.0 : 0.0, left - l.amount / 100.0 * (life ? maxLife_ : topShield_));
                continue;
            }
            if (l.every <= 0.0) continue;
            // Several within a step at more than 100 a second; else one each time `every` seconds are over.
            const double before = std::floor((step - 1) / (l.every * kStepsPerSecond) + 1e-9);
            const double times = std::floor(step / (l.every * kStepsPerSecond) + 1e-9) - before;
            if (times <= 0.0) continue;
            if (l.pool == Loss::Pool::Mana) continue;   // Mana taken before Life is not lowered by it
            double& pool = l.pool == Loss::Pool::Shield ? shield_ : life_;
            const double top = l.pool == Loss::Pool::Shield ? topShield_ : maxLife_;
            const double amount = times * (l.of == Loss::Of::Flat ? l.amount : l.amount / 100.0 * (l.of == Loss::Of::Max ? top : l.of == Loss::Of::MaxPools ? maxLife_ + topShield_ : pool));
            if (l.pool == Loss::Pool::Damage) {
                take(amount, step);
                lastHit_ = step;
                if (charging_ && !firm(step)) charging_ = false;
            } else if (pool > 0.0) {
                pool = std::max(l.pool == Loss::Pool::Shield ? 0.0 : std::min(pool, 1.0), pool - amount);
            }
        }
    }
    // Life lost, not damage: Temporary Life first, then Life.
    void lose(double amount) {
        const double extra = std::min(temporary_, amount);
        temporary_ -= extra;
        life_ -= amount - extra;
    }
    void startCharge(int step) {
        charging_ = true;
        chargeStart_ = step;
    }
    // Whether a hit leaves the charge going.
    bool firm(int step) const {
        const Defences::ShieldCharge& c = d_.shieldCharge;
        return step - chargeStart_ < c.firmSeconds * kStepsPerSecond || shield_ < c.firmBelow * topShield_;
    }
    double charge(int step) {
        if (shield_ >= topShield_) {
            charging_ = false;
            return 0.0;
        }
        if (chargeStarts_ > 0 && step % chargeStarts_ == 0) startCharge(step);
        else if (!charging_ && step > lastHit_ + chargeDelay_) startCharge(step);
        return charging_ ? kChargeShare * topShield_ * d_.shieldCharge.speedAt(shield_ / topShield_) / kStepsPerSecond : 0.0;
    }
    void recover(int step) {
        if (low_ && life_ >= kLowLife * maxLife_) {   // The Brave's Dirge
            low_ = false;
            if (d_.leaveLowLess > 0.0) takeLess(d_.leaveLowLess, d_.leaveLowSeconds, step);
        }
        if (d_.barrierEvery > 0.0 && barrier_ <= 0.0 && step % toSteps(d_.barrierEvery) == 0) barrier_ = d_.barrierShield, barrierHits_ = 0;
        if (d_.stoneskinEvery > 0.0 && step % toSteps(d_.stoneskinEvery) == 0) stoneskin_ = d_.stoneskin;
        if (d_.bulwarkEvery > 0.0 && step % toSteps(d_.bulwarkEvery) == 0) bulwark_ = d_.bulwark;
        if (d_.temporaryLifeEvery > 0.0 && step % toSteps(d_.temporaryLifeEvery) == 0) temporary_ = std::max(temporary_, d_.temporaryLife);
        mana_ = std::min(std::max(mana_, d_.unsealedMana), mana_ + std::max(0.0, d_.manaRecovery + d_.tonicMana - d_.manaSpent) / kStepsPerSecond);
        lose(due(losing_, step));
        if (saves_) pay(step);
        for (const Defences::Restore& r : d_.restores)
            if (r.every > 0.0 && step % toSteps(r.every) == 0) restore(r);
        life_ = std::min(topLife_, life_ + d_.lifeRegenPerSecond / kStepsPerSecond + due(restoringLife_, step));
        shield_ = std::min(topShield_, shield_ + charge(step) + due(restoringShield_, step));
    }
    double missingLife() const { return maxLife_ - life_; }   // sealed Life counts (tlidb Life Regain)
    double missingShield() const { return topShield_ - shield_; }
    // A restore, for `share` of it (Block's chance).
    void restore(const Defences::Restore& r, double share = 1.0) {
        using Of = Defences::Restore::Of;
        if (r.pool == Defences::Restore::Pool::Mana) return;
        const bool ofLife = r.pool == Defences::Restore::Pool::Life;
        if (ofLife && d_.cannotRestoreLife) return;
        const double of = r.of == Of::Max ? (ofLife ? maxLife_ : topShield_) : ofLife ? missingLife() : missingShield();
        const double amount = share * (r.of == Of::Flat ? r.amount : r.amount / 100.0 * of);
        double& pool = ofLife ? life_ : shield_;
        pool = std::min(ofLife ? topLife_ : topShield_, pool + amount);
    }
    // The restores an enemy's hit sets off, each at most once an interval.
    void react(std::string_view need, int step, double share = 1.0) {
        for (std::size_t i = 0; i < d_.restores.size(); ++i) {
            const Defences::Restore& r = d_.restores[i];
            if (r.need != need || step < ready_[i]) continue;
            ready_[i] = step + (r.interval > 0.0 ? toSteps(r.interval) : 1);
            restore(r, share);
        }
    }
    void regain(double& pool, double top, double missing, double percent, double asRestoration, std::vector<Parts>& restoring, int step) {
        pool = std::min(top, pool + missing * percent / 100.0);
        if (asRestoration <= 0.0 || missing <= 0.0) return;
        const int ticks = std::max(1, toSteps(d_.regainRestorationSeconds) / kRestorationTickSteps);
        const double each = missing * asRestoration / 100.0 / ticks;
        pool = std::min(top, pool + each);   // the first tick comes at once
        if (ticks > 1) restoring.push_back({each, ticks - 1, step + kRestorationTickSteps, kRestorationTickSteps});
    }

    const Defences& d_;
    bool saves_;   // many hits: whether d_.fatalSaves and the Restoration Skills work
    double topLife_, topShield_, life_, shield_, mana_;
    int chargeDelay_, chargeStarts_;   // steps: from the last hit, and between what starts it at once (0: nothing does)
    int lastHit_ = 0, chargeStart_ = 0;
    bool charging_ = false;
    double maxLife_, blocks_;
    double barrier_, stoneskin_, bulwark_;   // what is left of them
    int barrierHits_ = 0;      // taken by this one while the Energy Shield was low
    std::vector<int> ready_;   // when each restore a hit sets off can come again
    std::vector<int> saveReady_, fullReady_;   // ... and each of d_.fatalSaves, and of the losses at a full pool
    double less_ = 1.0;            // the hits' size until lessUntil_ (steps), after a save
    int lessUntil_ = 0;
    std::vector<Stock> stock_;
    struct Healing {
        const Defences::RestorationSkill* skill;
        double each;   // a step
        int until;
    };
    std::vector<Healing> healing_;   // the heals under way
    int severe_ = -1;                // the step of the last Severe Injury
    bool low_ = false;             // at Low Life when last looked at
    double temporary_ = d_.temporaryLife;
    std::vector<Parts> losing_, held_, delayed_, restoringLife_, restoringShield_;
};

// The biggest hit, up to `most`, that does not kill.
double biggest(const Defences& d, double most, double every, double seconds) {
    double lives = 0.0, dies = most;
    if (!timeOfDeath(d, most * (1.0 - 1e-9), every, seconds)) return most;
    for (int i = 0; i < 40; ++i) {
        const double hit = (lives + dies) / 2.0;
        (timeOfDeath(d, hit, every, seconds) ? dies : lives) = hit;
    }
    return lives;
}
} // namespace

std::optional<double> timeOfDeath(const Defences& d, double hit, double every, double seconds) {
    if (every <= 0.0) return Fight(d, false).run(hit, 1, 1);
    const int steps = toSteps(every);
    const int length = std::max(1, static_cast<int>(std::lround(seconds * kStepsPerSecond)));
    return Fight(d, true).run(hit, steps, (length - 1) / steps + 1);
}

HitSurvival hitSurvival(const Defences& d) {
    HitSurvival out;
    if (d.ehpPool <= 0.0 || d.unsealedLife <= 0.0) return out;
    out.impact = d.withBarrier(d.ehpPool / (1.0 - d.injuryBuffer / 100.0) / std::max(0.01, 1.0 - d.held));   // the buffer: at most 80%
    out.full = biggest(d, out.impact, 0.0, 0.0);
    if (d.enemyHitEvery > 0.0) out.repeated = biggest(d, out.full, d.enemyHitEvery, d.enemyFightSeconds);
    return out;
}

} // namespace tob
