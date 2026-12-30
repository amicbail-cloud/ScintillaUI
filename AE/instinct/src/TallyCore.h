#pragma once
// Counts whether each round fired at a target landed, so the shown chance can be checked against play. A shot hits when
// the target's health drops, or it dies, shortly after. Plain logic, no game types.
#include <cstdint>
#include <vector>

namespace Scintilla::Tally {

inline constexpr double kFlight = 0.6;   // seconds a round has to land
inline constexpr double kEarly = 0.15;   // a hit can show a frame or so before the round is seen to leave
inline constexpr double kDrop = 1.0;     // less than this is bleeding or burning, not a round

struct Result { double chance = 0; bool hit = false; };

class Hits {
public:
    int fired = 0, hit = 0;
    double expected = 0;

    std::uint32_t Target() const { return id_; }
    bool Waiting() const { return !waiting_.empty(); }

    // The watched target's health, once a frame. Another id starts afresh.
    std::vector<Result> Watch(std::uint32_t id, double health, bool dead, double dt) {
        if (id != id_) Forget(id);
        std::vector<Result> out;
        const bool dropped = known_ && (dead ? !wasDead_ : health < health_ - kDrop);
        known_ = true;
        health_ = health;
        wasDead_ = dead;
        early_ -= dt;
        if (dropped) {
            if (!waiting_.empty()) Settle(out, true);
            else early_ = kEarly;
        }
        for (auto& shot : waiting_) shot.left -= dt;
        while (!waiting_.empty() && (waiting_.front().left <= 0 || dead)) Settle(out, false);
        return out;
    }

    // Rounds that just left the gun at the watched target.
    std::vector<Result> Fired(std::uint32_t id, int rounds, double chance) {
        if (id != id_) Forget(id);
        std::vector<Result> out;
        for (int i = 0; i < rounds; ++i) {
            waiting_.push_back({chance, kFlight});
            if (early_ > 0) {
                early_ = 0;
                Settle(out, true);
            }
        }
        return out;
    }

private:
    struct Shot { double chance, left; };

    void Forget(std::uint32_t id) {
        id_ = id;
        waiting_.clear();
        known_ = wasDead_ = false;
        early_ = 0;
    }
    void Settle(std::vector<Result>& out, bool landed) {
        const double chance = waiting_.front().chance;
        waiting_.erase(waiting_.begin());
        ++fired;
        hit += landed ? 1 : 0;
        expected += chance;
        out.push_back({chance, landed});
    }

    std::uint32_t id_ = 0;
    std::vector<Shot> waiting_;
    double health_ = 0, early_ = 0;
    bool known_ = false, wasDead_ = false;
};

}
