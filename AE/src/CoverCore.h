#pragma once
// Finding a corner to lean round: a wall close ahead that stops, with open space beyond its end. Plain logic; the
// caller supplies the ray.
#include <cmath>
#include <optional>

namespace Scintilla::Cover {

struct Point { double x = 0, y = 0, z = 0; };

inline constexpr double kWallReach = 90.0;    // how close the wall ahead has to be, game units
inline constexpr double kPast = 110.0;        // past a real edge the way is clear at least this far beyond the wall
inline constexpr double kFlat = 20.0;         // and just inside it the wall keeps about the same depth
inline constexpr double kLower = 25.0;        // a corner runs up and down, so it is there lower as well
inline constexpr double kWidest = 55.0;       // an edge farther to the side than this is out of reach
inline constexpr double kGun = 10.0;          // the gun sits this far right of the character's middle
inline constexpr double kClear = 9.0;         // how far past the edge the gun has to get
inline constexpr double kMostLean = 48.0;

struct Corner {
    int side = 0;         // -1 left, +1 right
    double edge = 0;      // sideways from the character's middle to the edge
    double wall = 0;      // ahead to the wall
    double lean = 0;      // how far the gun has to move to clear it
};

inline double Needed(int side, double edge) { return std::fmax(0.0, edge - side * kGun + kClear); }

// `ray(from, to)` returns how far along (0..1) something solid is, or nothing when the way is clear.
// `chest` is the point the looking starts from, `heading` clockwise from +y.
template <class Ray>
std::optional<Corner> Find(Ray&& ray, const Point& chest, double heading) {
    const double fx = std::sin(heading), fy = std::cos(heading), rx = std::cos(heading), ry = -std::sin(heading);
    const auto at = [&](double side, double ahead, double down) {
        return Point{chest.x + rx * side + fx * ahead, chest.y + ry * side + fy * ahead, chest.z - down};
    };
    const std::optional<double> front = ray(chest, at(0, kWallReach, 0));
    if (!front) return std::nullopt;
    const double wall = *front * kWallReach, reach = wall + kPast;
    // How far ahead something solid is, from a spot beside the character.
    const auto depth = [&](double side, double down) -> std::optional<double> {
        const auto hit = ray(at(side, 0, down), at(side, reach, down));
        return hit ? std::optional<double>(*hit * reach) : std::nullopt;
    };

    std::optional<Corner> best;
    for (const int side : {-1, 1}) {
        constexpr double kStep = 6.0;
        for (double d = kStep; d <= kWidest + 0.01; d += kStep) {
            if (ray(chest, at(side * d, 0, 0))) break;  // something beside them: no room that way
            if (depth(side * d, 0)) continue;
            double blocked = d - kStep, clear = d;
            for (int i = 0; i < 4; ++i) {
                const double middle = (blocked + clear) / 2;
                (depth(side * middle, 0) ? blocked : clear) = middle;
            }
            // A real edge: open a good way past it (not a crack), a face of even depth up to it (not a wall that
            // bends away), and the same lower down (not a ledge or a hole).
            const auto face = depth(side * (clear - 4), 0), back = depth(side * (clear - 16), 0);
            const bool edge = face && back && std::abs(*face - *back) <= kFlat && !depth(side * (clear + 8), 0) &&
                !depth(side * (clear + 22), 0) && depth(side * (clear - 10), kLower) &&
                !depth(side * (clear + 10), kLower);
            const double lean = Needed(side, clear);
            if (edge && lean <= kMostLean && (!best || lean < best->lean)) best = Corner{side, clear, wall, lean};
            break;
        }
    }
    return best;
}

// Holds a corner steady. Once leaning, that corner is kept until aiming stops, whatever else is seen. Before that
// it lasts a moment after the rays lose it. The lean glides in and out.
class Peek {
public:
    static constexpr double kHold = 0.35, kSpeed = 9.0;

    void Step(const std::optional<Corner>& found, bool wanted, double dt) {
        dt = std::fmax(0.0, dt);
        if (!wanted) held_ = false;
        if (!held_) {
            if (found) { corner_ = found; lost_ = 0; }
            else if ((lost_ += dt) > kHold) corner_.reset();
            if (wanted && corner_) { held_ = true; side_ = corner_->side; reach_ = corner_->lean; }
        }
        blend_ += ((held_ ? 1.0 : 0.0) - blend_) * (1.0 - std::exp(-kSpeed * dt));
        if (!held_ && blend_ < 0.005) blend_ = 0;
    }
    void Drop() { held_ = false; corner_.reset(); }
    void Reset() { Drop(); blend_ = 0; lost_ = 0; }
    const std::optional<Corner>& Near() const { return corner_; }
    bool Held() const { return held_; }
    double Blend() const { return blend_; }               // 0 upright to 1 fully leaned
    int Side() const { return side_; }
    double Offset() const { return side_ * reach_ * blend_; }  // sideways, right positive

private:
    std::optional<Corner> corner_;
    bool held_ = false;
    int side_ = 1;
    double reach_ = 0, blend_ = 0, lost_ = 0;
};

}
