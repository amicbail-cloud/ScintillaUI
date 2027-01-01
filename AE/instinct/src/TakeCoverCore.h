#pragma once
// Taking cover with the game's own animations. Crouch pressed close to a wall: the player is put on the animation set
// the enemies use and told to take cover; crouch again, move, aim or fire and they come out. The idea of borrowing the
// enemies' set is from Tactical Cover for Starfield by Dovahkiin Daddy; the code here is our own.
// Plain logic, no game types. Headings are clockwise from north, as the game has them.
#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace Scintilla::TakeCover {

inline constexpr double kReach = 80.0;                // a wall further from their middle than this is not taken
inline constexpr double kLow = 50.0, kTall = 112.0;   // above the feet: cover has to stop a ray here, and tall here too
inline constexpr double kSpread = 16.0;               // how far to the side the two rays that find the face go
inline constexpr double kOpenFrom = 20.0, kOpenTo = 110.0, kOpenStep = 10.0;  // looking along the wall for its end

struct Found {
    double nx = 0, ny = 1;  // out of the wall, towards the player
    double away = 0;        // from their middle to its face
    bool tall = false;
    double openRight = -1, openLeft = -1;  // how far to the end of it, facing it; -1 if it goes on
    // Facing the wall, their right.
    double RightX() const { return -ny; }
    double RightY() const { return nx; }
};

// ray(x, y, z, dx, dy, reach) gives how far along (dx, dy) something is, or nothing.
template <class Ray>
std::optional<Found> Find(double x, double y, double z, double heading, Ray&& ray) {
    // The nearest thing all round, what is ahead counting as nearer than what is behind.
    double best = 1e9, angle = 0;
    for (int i = 0; i < 16; ++i) {
        const double a = heading + i * std::numbers::pi / 8.0;
        const auto d = ray(x, y, z + kLow, std::sin(a), std::cos(a), kReach);
        if (!d) continue;
        const double worth = *d * (1.0 + 0.25 * (1.0 - std::cos(a - heading)));
        if (worth < best) {
            best = worth;
            angle = a;
        }
    }
    if (best >= 1e9) return std::nullopt;
    // The face of it, from where rays either side of that one land. A post has nothing either side.
    const double dx = std::sin(angle), dy = std::cos(angle);
    const auto middle = ray(x, y, z + kLow, dx, dy, kReach);
    if (!middle) return std::nullopt;
    double ex[2]{x + dx * *middle, x + dx * *middle}, ey[2]{y + dy * *middle, y + dy * *middle};
    int beside = 0;
    for (int i = 0; i < 2; ++i) {
        const double off = i ? kSpread : -kSpread, sx = x + dy * off, sy = y - dx * off;
        const auto d = ray(sx, sy, z + kLow, dx, dy, kReach + 30.0);
        if (!d || std::abs(*d - *middle) > 26.0) continue;
        ex[i] = sx + dx * *d;
        ey[i] = sy + dy * *d;
        ++beside;
    }
    if (!beside) return std::nullopt;
    const double tx = ex[1] - ex[0], ty = ey[1] - ey[0], length = std::hypot(tx, ty);
    if (length < 1.0) return std::nullopt;
    Found cover;
    cover.nx = -ty / length;
    cover.ny = tx / length;
    if (cover.nx * dx + cover.ny * dy > 0) {
        cover.nx = -cover.nx;
        cover.ny = -cover.ny;
    }
    cover.away = (x - ex[0]) * cover.nx + (y - ey[0]) * cover.ny;
    if (cover.away <= 0 || cover.away > kReach) return std::nullopt;
    const double reach = cover.away + 30.0;
    const auto blocked = [&](double along, double height) {
        return ray(x + cover.RightX() * along, y + cover.RightY() * along, z + height, -cover.nx, -cover.ny, reach)
            .has_value();
    };
    cover.tall = blocked(0, kTall);
    const double height = cover.tall ? kTall : kLow;
    for (const int side : {1, -1})
        for (double along = kOpenFrom; along <= kOpenTo; along += kOpenStep)
            if (!blocked(along * side, height)) {
                (side > 0 ? cover.openRight : cover.openLeft) = along;
                break;
            }
    return cover;
}

// Which side to take: the nearer end, or, with none or neither nearer, the side the camera looks over.
inline int Side(const Found& cover, double cameraHeading) {
    const double right = cover.openRight < 0 ? 1e9 : cover.openRight, left = cover.openLeft < 0 ? 1e9 : cover.openLeft;
    if (right != left) return right < left ? 1 : -1;
    return std::sin(cameraHeading) * cover.RightX() + std::cos(cameraHeading) * cover.RightY() >= 0 ? 1 : -1;
}

inline const char* EnterEvent(bool tall, int side) {
    if (tall) return side > 0 ? "enterCoverStandingRight" : "enterCoverStandingLeft";
    return side > 0 ? "enterCoverRight" : "enterCoverLeft";
}

// Which way they are turned in cover: 0 towards the wall, 1 their back to it, 2 left as they stood.
inline double Facing(const Found& cover, int choice, double heading) {
    if (choice == 0) return std::atan2(-cover.nx, -cover.ny);
    if (choice == 1) return std::atan2(cover.nx, cover.ny);
    return heading;
}

// The order things happen in. The animation set takes a moment to change, and the graph takes no notice of what arrives
// while it is changing, so each step waits.
enum class State { Out, Switching, Entering, In, Leaving };
enum class Do { Nothing, SwitchAway, Enter, Exit, SwitchBack };

struct Seen {
    bool start = false;     // crouch just pressed, with cover found
    bool leave = false;     // something that takes them out
    bool drop = false;      // out at once, with no animation: a menu, a load, a ride
    bool switched = false;  // the animation set is the enemies'
    bool taken = false;     // the last Enter was accepted
};

inline constexpr double kSettle = 0.25, kGiveUpSwitch = 1.0, kRetry = 0.3, kOutFor = 0.4;
inline constexpr int kTries = 5;

class Machine {
public:
    Do Step(double dt, const Seen& seen) {
        time_ += std::clamp(dt, 0.0, 0.1);
        if (state_ != State::Out && seen.drop) return Move(State::Out, Do::SwitchBack);
        switch (state_) {
        case State::Out:
            if (seen.start && !seen.drop) {
                tries_ = 0;
                return Move(State::Switching, Do::SwitchAway);
            }
            return Do::Nothing;
        case State::Switching:
            if (seen.leave) return Move(State::Out, Do::SwitchBack);
            // If the tag never goes, the event is still sent, so that the log says what the game made of it.
            if (time_ >= (seen.switched ? kSettle : kGiveUpSwitch)) {
                tries_ = 1;
                return Move(State::Entering, Do::Enter);
            }
            return Do::Nothing;
        case State::Entering:
            if (seen.taken) return Move(State::In, Do::Nothing);
            if (seen.leave || (time_ >= kRetry && tries_ >= kTries)) return Move(State::Out, Do::SwitchBack);
            if (time_ >= kRetry) {
                ++tries_;
                time_ = 0;
                return Do::Enter;
            }
            return Do::Nothing;
        case State::In:
            if (seen.leave) return Move(State::Leaving, Do::Exit);
            return Do::Nothing;
        case State::Leaving:
            if (time_ >= kOutFor) return Move(State::Out, Do::SwitchBack);
            return Do::Nothing;
        }
        return Do::Nothing;
    }
    State Now() const { return state_; }
    int Tries() const { return tries_; }
    void Reset() { *this = {}; }

private:
    Do Move(State to, Do what) {
        state_ = to;
        time_ = 0;
        return what;
    }
    State state_ = State::Out;
    double time_ = 0;
    int tries_ = 0;
};

}
