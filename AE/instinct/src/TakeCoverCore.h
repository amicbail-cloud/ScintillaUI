#pragma once
// Taking cover with the game's own animations. The action button held close to a wall: the player is put on the
// animation set the enemies use, brought up against the wall, to the corner if there is one, and told to take cover.
// They stay put until they let go of it (the button held again, or the stick held away from the wall) or fire in the
// open; the stick to either side turns them that way; leaning or aiming brings them out to look, and letting go puts
// them back. By a corner the trigger alone fires round it unseen. The idea of borrowing the enemies' set is from Tactical Cover for Starfield by Dovahkiin Daddy; the code
// here is our own.
// Plain logic, no game types. Headings are clockwise from north, as the game has them.
#include <string_view>
#include <array>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace Scintilla::TakeCover {

inline constexpr double kReach = 80.0;                // a wall further from their middle than this is not taken
inline constexpr double kLow = 50.0, kTall = 112.0;   // above the feet: cover has to stop a ray here, and tall here too
inline constexpr double kSpread = 16.0;               // how far to the side the two rays that find the face go
inline constexpr double kOpenFrom = 20.0, kOpenTo = 110.0, kOpenStep = 10.0;  // looking along the wall for its end
inline constexpr double kStand = 22.0;                // from the wall to their middle, as near as they are brought
inline constexpr double kClear = 24.0;                // their middle is kept this far inside either end

struct Found {
    double nx = 0, ny = 1;  // out of the wall, towards the player
    double away = 0;        // from their middle to its face
    bool tall = false;
    double openRight = -1, openLeft = -1;  // how far to the end of it, facing it; -1 if it goes on
    double endRight = -1, endLeft = -1;    // the same, found closely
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
                // The end lies between the last place that had wall and this one.
                double has = along > kOpenFrom ? along - kOpenStep : 0.0, not_ = along;
                for (int i = 0; i < 5; ++i) {
                    const double half = (has + not_) / 2;
                    (blocked(half * side, height) ? has : not_) = half;
                }
                (side > 0 ? cover.endRight : cover.endLeft) = has;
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

// The wall as a line on the ground: a place on its face, the way out of it, and how far along it each end lies, facing
// it, from that place. -1 where it goes on.
struct Wall {
    double x = 0, y = 0, nx = 0, ny = 1, right = -1, left = -1;
    double Out(double px, double py) const { return (px - x) * nx + (py - y) * ny; }
    double Along(double px, double py) const { return (px - x) * -ny + (py - y) * nx; }  // towards their right
};

inline Wall WallOf(const Found& cover, double px, double py) {
    return {px - cover.nx * cover.away, py - cover.ny * cover.away, cover.nx, cover.ny, cover.endRight, cover.endLeft};
}

// How far along the wall something `wide` either side has to move to be `clear` inside its ends. Between two ends too
// close together it is centred.
inline double Inside(const Wall& wall, double low, double high, double clear) {
    const bool overRight = wall.right >= 0 && high > wall.right - clear;
    const bool overLeft = wall.left >= 0 && low < -(wall.left - clear);
    if (wall.right >= 0 && wall.left >= 0 && (high - low) > wall.right + wall.left - 2 * clear)
        return (wall.right - wall.left) / 2 - (low + high) / 2;
    if (overRight) return wall.right - clear - high;
    if (overLeft) return -(wall.left - clear) - low;
    return 0;
}

struct Spot { double x = 0, y = 0; };

// Where their middle belongs: close to the wall, and clear of its ends.
inline Spot Stand(const Wall& wall, double px, double py) {
    const double out = kStand - wall.Out(px, py), at = wall.Along(px, py);
    const double along = Inside(wall, at, at, kClear);
    return {px + wall.nx * out - wall.ny * along, py + wall.ny * out + wall.nx * along};
}

// A rounded part of the body as the animation has it.
struct Part { double x = 0, y = 0, wide = 0; };

inline constexpr double kSkin = 0.5;       // left between the body and the wall
inline constexpr double kCorner = 4.0;     // and inside a corner
inline constexpr double kMostPress = 24.0;  // the body is never drawn further from where the game has it than this

// How far to draw the body as a whole so that its nearest part touches the wall and none of it shows past an end.
template <class Parts>
Spot Press(const Wall& wall, const Parts& parts) {
    double nearest = 1e9, low = 1e9, high = -1e9;
    for (const Part& p : parts) {
        nearest = std::min(nearest, wall.Out(p.x, p.y) - p.wide);
        low = std::min(low, wall.Along(p.x, p.y) - p.wide);
        high = std::max(high, wall.Along(p.x, p.y) + p.wide);
    }
    if (nearest >= 1e9) return {};
    const double in = std::clamp(nearest - kSkin, -kMostPress, kMostPress);
    const double along = std::clamp(Inside(wall, low, high, kCorner), -kMostPress, kMostPress);
    return {-wall.nx * in - wall.ny * along, -wall.ny * in + wall.nx * along};
}

// The left stick as the screen shows it, against the wall: how much of it points away from the wall, and how much
// along it towards their right when facing it.
struct Push { double away = 0, right = 0; };

inline Push Stick(const Found& cover, double cameraHeading, double x, double y) {
    const double east = std::sin(cameraHeading) * y + std::cos(cameraHeading) * x;
    const double north = std::cos(cameraHeading) * y - std::sin(cameraHeading) * x;
    return {east * cover.nx + north * cover.ny, east * cover.RightX() + north * cover.RightY()};
}

inline constexpr double kCornerStand = 26.0;  // from the corner to their middle, where they go by one
inline constexpr double kCornerWalk = 150.0;  // a corner further along the wall than this is not gone to
inline constexpr double kCornerBy = 60.0;     // and one nearer than this, the way they face, can be looked round

// The corner to go to: the nearer end of the wall within reach of `at` along it, or, with neither nearer, the one the
// camera looks towards. 1 for their right facing the wall, -1 for their left.
inline std::optional<int> CornerSide(const Wall& wall, double at, double cameraHeading, double reach) {
    const double right = wall.right < 0 ? 1e9 : wall.right - at, left = wall.left < 0 ? 1e9 : wall.left + at;
    if (std::min(right, left) > reach) return std::nullopt;
    if (std::abs(right - left) > 10.0) return right < left ? 1 : -1;
    return std::sin(cameraHeading) * -wall.ny + std::cos(cameraHeading) * wall.nx >= 0 ? 1 : -1;
}

// Where their middle belongs by the corner on that side: against the wall, and just inside its end.
inline Spot AtCorner(const Wall& wall, int side) {
    double along = side > 0 ? wall.right - kCornerStand : -(wall.left - kCornerStand);
    if (wall.right >= 0 && wall.left >= 0 && wall.right + wall.left < 2 * kCornerStand)
        along = (wall.right - wall.left) / 2;
    return {wall.x + wall.nx * kStand - wall.ny * along, wall.y + wall.ny * kStand + wall.nx * along};
}

// Whether the wall ends close by on the side they face, from `at` along it.
inline bool ByCorner(const Wall& wall, int side, double at) {
    const double end = side > 0 ? wall.right : wall.left;
    return end >= 0 && end - side * at <= kCornerBy;
}

// A button or a stick held long enough. It counts once, and has to be let go before it can count again. A press that
// began while the button had other work to do is left to that work.
class Held {
public:
    explicit Held(double needs) : needs_(needs) {}
    bool Step(double dt, bool down, bool free = true) {
        if (!down) {
            Reset();
            return false;
        }
        if (!free) spent_ = true;
        if (spent_) return false;
        time_ += std::clamp(dt, 0.0, 0.1);
        if (time_ < needs_) return false;
        spent_ = true;
        return true;
    }
    void Spend() { spent_ = true; }  // what is down now does not count
    void Reset() { time_ = 0; spent_ = false; }

private:
    double needs_, time_ = 0;
    bool spent_ = false;
};

inline constexpr double kHoldButton = 0.35, kHoldAway = 0.3, kHoldAcross = 0.15;

// The order things happen in. The animation set takes a moment to change, and the graph takes no notice of what arrives
// while it is changing, so each step waits. Turning to face the other way is asked for straight across first (Crossing);
// where the game will not have that, they come out and go in again (Turning).
// A change of height is the game's own: sent the other height's signal, its cover animations go down or stand up where
// they are (Shifting). Only where the game will not have it do they come out and go in again.
enum class State { Out, Switching, Entering, In, Crossing, Turning, Peeking, Leaving, Shifting };
enum class Do { Nothing, SwitchAway, Enter, Cross, Shift, Exit, SwitchBack };

struct Seen {
    bool start = false;     // the action button held, with cover found
    bool leave = false;     // something that takes them out
    bool drop = false;      // out at once, with no animation: a menu, a load, a ride
    bool switched = false;  // the animation set is the enemies'
    bool taken = false;     // the last Enter or Cross was accepted
    bool turn = false;      // to face the other way
    bool stance = false;    // between standing and crouched
    bool crossed = false;   // and the figure has come round to it
    bool peek = false;      // leaning or aiming: out to look for as long as it lasts
};

inline constexpr double kSettle = 0.25, kGiveUpSwitch = 1.0, kRetry = 0.3, kOutFor = 0.4;
inline constexpr double kCrossLeast = 0.25, kCrossWait = 0.8;
inline constexpr double kShiftFor = 1.2;  // the game's stand-to-crouch animation in cover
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
            if (seen.peek) return Move(State::Peeking, Do::Exit);
            if (seen.turn) return Move(State::Crossing, Do::Cross);
            if (seen.stance) return Move(State::Shifting, Do::Shift);
            return Do::Nothing;
        case State::Shifting:
            if (seen.leave) return Move(State::Leaving, Do::Exit);
            if (seen.peek) return Move(State::Peeking, Do::Exit);
            if (!seen.taken) return Move(State::Turning, Do::Exit);  // out, and in again at the other height
            if (time_ >= kShiftFor) return Move(State::In, Do::Nothing);
            return Do::Nothing;
        case State::Crossing:
            if (seen.leave) return Move(State::Leaving, Do::Exit);
            if (seen.peek) return Move(State::Peeking, Do::Exit);
            if (!seen.taken) return Move(State::Turning, Do::Exit);  // out, and in again the other way
            if (seen.crossed && time_ >= kCrossLeast) return Move(State::In, Do::Nothing);
            if (time_ >= kCrossWait) return Move(State::Turning, Do::Exit);
            return Do::Nothing;
        case State::Turning:
            if (seen.leave) {
                state_ = State::Leaving;  // already on the way out
                return Do::Nothing;
            }
            if (seen.peek) return Move(State::Peeking, Do::Nothing);
            if (time_ >= kOutFor) {
                tries_ = 1;
                return Move(State::Entering, Do::Enter);
            }
            return Do::Nothing;
        case State::Peeking:
            if (seen.leave) return Move(State::Leaving, Do::Nothing);
            if (!seen.peek && time_ >= kOutFor) {
                tries_ = 1;
                return Move(State::Entering, Do::Enter);
            }
            return Do::Nothing;
        case State::Leaving:
            if (time_ >= kOutFor) return Move(State::Out, Do::SwitchBack);
            return Do::Nothing;
        }
        return Do::Nothing;
    }
    State Now() const { return state_; }
    int Tries() const { return tries_; }
    double Time() const { return time_; }  // how long it has been where it is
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

// Behind something low and by a corner there are two ways out: round the side or over the top. A push of the stick
// chooses, up for over and towards the corner for the side, and the arrow on screen shows which until another push.
// `side` is whether the side is chosen already, `right` and `away` the stick as the wall sees it, `faced` the way they
// face.
inline bool OutTheSide(bool side, double right, double away, int faced) {
    if (-away > 0.6 && -away >= std::abs(right)) return false;
    if (right * faced > 0.6 && std::abs(right) > std::abs(away)) return true;
    return side;
}

// The game's names for its signals are the same whatever the capitals.
inline bool Same(std::string_view a, std::string_view b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        const auto low = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
        return low(x) == low(y);
    });
}

// The game fires from low cover round the side or over the top according to which of two signals starts the shot.
// The signal to send in place of `event`, if the other one is wanted.
inline std::optional<std::string_view> OtherShot(std::string_view event, bool over) {
    constexpr std::array<std::array<std::string_view, 2>, 2> kShots{
        {{"attackStart", "attackStartOver"}, {"attackStartAuto", "attackStartAutoOver"}}};
    for (const auto& shot : kShots)
        if (Same(event, shot[over ? 0 : 1])) return shot[over ? 1 : 0];
    return std::nullopt;
}

// A held trigger for a gun that fires one shot at a pull. The game plays automatic fire for as long as it is held in
// blind fire, so it is held until a shot has gone, let go for a moment, and pulled again. A quick pull is held on for
// them until its shot goes, as raising the gun takes longer than a tap.
struct SingleShots {
    static constexpr double kGap = 0.3, kSettle = 1.5, kTap = 1.6, kRetry = 1.5;  // seconds
    // Each time the game reads the controller: whether they hold the trigger, the time, and whether the gun is still
    // busy firing. Returns whether the game is to see it held.
    bool Held(bool real, double now, bool firing = false) {
        if (real && !was) { wanted = now + kTap; since = now; }
        was = real;
        // Let go after a shot until the game has done with it: a pull made while it is still firing is lost.
        if (now < let || (spent && firing && now < let + kSettle)) { since = now; return false; }
        spent = false;
        const bool held = real || now < wanted;
        if (!held) since = now;
        else if (now - since > kRetry) { let = now + kGap; since = now; return false; }  // no shot: pull again
        return held;
    }
    void Shot(double now) { let = since = now + kGap; wanted = 0; spent = true; }
    void Reset() { *this = {}; }

    bool was = false, spent = false;
    double wanted = 0, let = 0, since = 0;
};
}
