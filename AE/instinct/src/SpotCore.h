#pragma once
// Finding places to take cover, from rays alone: the edges of doorways and hallways, and things low enough to crouch
// behind. No game types: what a ray strikes is asked of a function given from outside.
#include "TouchCore.h"
#include <functional>
#include <numbers>
#include <optional>
#include <vector>

namespace Scintilla::Spot {
using Pose::Vec;
using Pose::Dot;
using Pose::Length;
using Pose::Unit;

// How there along the way from one place to another something solid is, if anything is.
using Cast = std::function<std::optional<double>(Vec from, Vec to)>;

inline constexpr double kMetre = 70.0;
inline constexpr double kSight = 600.0;                       // how there round the player is looked
inline constexpr double kLow = 35.0, kChest = 95.0, kHead = 115.0;  // heights felt at, above the floor
inline constexpr double kTall = 105.0;                        // 1.5 m: anything lower is crouched behind
inline constexpr double kLeast = 30.0;                        // lower than this hides nobody
inline constexpr double kStand = 30.0, kGive = 9.0, kStep = 8.0;
inline constexpr int kWays = 72;                              // rays round a full turn

// The standing and crouched figures the boxes are drawn as: across, out from the wall, and up.
inline constexpr double kBodyWide = 40.0, kBodyDeep = 25.0, kBodyTall = 125.0, kCrouchDeep = 38.0, kCrouchTall = 75.0;

struct Edge {
    Vec foot;           // where the wall ends, on the floor
    Vec along;          // along the wall, out into the opening
    Vec out;            // square out of the wall, towards where one would stand
    double run = 0;     // how much wall lies unbroken back from the edge, to a metre
    double reveal = 0;  // how there round the corner its other face goes, to a metre
};
struct Low {
    Vec from, to;       // along the foot of it
    Vec out;
    double top = 0;     // above the floor
};

inline Vec Way(int i) {
    const double a = 2.0 * std::numbers::pi * i / kWays;
    return {std::sin(a), std::cos(a), 0};
}

// The floor's height under a place, felt for from `from` above it.
inline std::optional<double> Floor(const Cast& cast, Vec above) {
    const auto down = cast(above, above + Vec{0, 0, -260});
    if (!down) return std::nullopt;
    return above.z - *down;
}

// A flat upright face, found by two rays side by side: a place on it, and the ways along and out of it.
struct Face { Vec at, along, out; };
inline std::optional<Face> FaceAt(const Cast& cast, Vec from, Vec way, Vec aside) {
    const auto one = cast(from, from + way * (kSight + 100));
    const Vec second = Unit(way + aside * 0.025);
    const auto two = cast(from, from + second * (kSight + 100));
    if (!one || !two || std::abs(*one - *two) > 30) return std::nullopt;
    const Vec a = from + way * *one, b = from + second * *two;
    const Vec along = Unit(a - b);
    Vec out{along.y, -along.x, 0};
    if (Dot(out, way) > 0) out = out * -1.0;
    if (-Dot(out, way) < 0.25) return std::nullopt;  // looked along too nearly to be sure of
    return Face{a, along, out};
}

// Where the unbroken wall through `face` ends going `face.along`, if it ends at an opening.
inline std::optional<Edge> EdgeOf(const Cast& cast, const Face& face, double floor) {
    const Vec base{face.at.x, face.at.y, floor}, up{0, 0, 1};
    const auto look = [&](double s, double height) {
        const Vec from = base + face.along * s + face.out * kStand + up * height;
        return cast(from, from - face.out * (kStand + 70));
    };
    const auto on = [&](double s, double height) {
        const auto d = look(s, height);
        return d && std::abs(*d - kStand) <= kGive;
    };
    const auto deep = [&](double s, double height) {
        const auto d = look(s, height);
        return !d || *d > kStand + 60;
    };
    if (!on(0, kChest)) return std::nullopt;
    double last = 0, past = -1;
    for (double s = kStep; s <= 420; s += kStep) {
        if (on(s, kChest)) { last = s; continue; }
        if (!deep(s, kChest)) return std::nullopt;  // something standing against it, or a shallow recess
        past = s;
        break;
    }
    if (past < 0) return std::nullopt;
    while (past - last > 1.0) {
        const double mid = (last + past) / 2;
        (on(mid, kChest) ? last : past) = mid;
    }
    const double edge = last;
    // A way through: open from knee to head, and wide enough to walk into. A window is not.
    for (const double s : {edge + 18, edge + 42})
        for (const double height : {kLow, kChest, kHead})
            if (!deep(s, height)) return std::nullopt;
    // And the wall by the edge is wall from knee to head.
    for (const double height : {kLow, kHead})
        if (!on(edge - 8, height)) return std::nullopt;

    Edge found;
    found.foot = base + face.along * edge;
    found.along = face.along;
    found.out = face.out;
    for (double s = kStep; s <= kMetre + 1; s += kStep) {
        const double back = std::min(s, kMetre);
        if (!on(edge - back, kLow) || !on(edge - back, kChest) || !on(edge - back, kHead)) break;
        found.run = back;
        if (s + kStep > kMetre + 1 && on(edge - kMetre, kChest) && on(edge - kMetre, kHead)) found.run = kMetre;
    }
    if (found.run < kBodyWide) return std::nullopt;
    for (double depth = 5; depth <= kMetre; depth += 10) {
        const Vec from = found.foot + face.along * 20.0 - face.out * depth + up * kChest;
        const auto d = cast(from, from - face.along * 40.0);
        if (!d || std::abs(*d - 20) > 12) break;
        found.reveal = std::min(kMetre, depth + 5);
    }
    return found;
}

// The low thing whose face was struck, as there along as it stays low and unbroken.
inline std::optional<Low> LowOf(const Cast& cast, const Face& face, double floor) {
    const Vec base{face.at.x, face.at.y, floor}, up{0, 0, 1};
    const Vec top = base - face.out * 6.0 + up * (kTall + 3);
    const auto down = cast(top, top - up * (kTall + 3));
    if (!down || *down < 2) return std::nullopt;
    const double height = kTall + 3 - *down;
    if (height < kLeast || height > kTall) return std::nullopt;
    const double probe = std::min(kLow, height - 6);
    const auto good = [&](double s) {
        const Vec from = base + face.along * s + face.out * kStand;
        const auto low = cast(from + up * probe, from + up * probe - face.out * (kStand + 20));
        if (!low || std::abs(*low - kStand) > kGive + 3) return false;
        return !cast(from + up * (kTall + 7), from + up * (kTall + 7) - face.out * (kStand + 25));
    };
    if (!good(0)) return std::nullopt;
    double lo = 0, hi = 0;
    while (hi < 210 && good(hi + kStep)) hi += kStep;
    while (lo > -210 && good(lo - kStep)) lo -= kStep;
    if (hi - lo < kTall) return std::nullopt;
    return Low{base + face.along * lo, base + face.along * hi, face.out, height};
}

// Looks round from a place, a few rays at a time.
struct Sweep {
    Vec feet;
    int next = 0;
    std::vector<Edge> edges;
    std::vector<Low> lows;
    std::optional<double> lastAt, firstAt;
    int tried = 0;

    void Begin(Vec at) {
        feet = at;
        next = tried = 0;
        edges.clear();
        lows.clear();
        lastAt = firstAt = std::nullopt;
    }
    bool Done() const { return next >= kWays; }

    void TryEdge(const Cast& cast, Vec from, int ray, int step) {
        if (tried >= 28 || edges.size() >= 12) return;
        ++tried;
        // Looked at a little further from the gap, so both rays are on the wall.
        const Vec way = Way(ray - step), aside = Way(ray - 2 * step) - way;
        const auto face = FaceAt(cast, from, way, Unit(aside));
        if (!face) return;
        const auto floor = Floor(cast, {face->at.x + face->out.x * 15, face->at.y + face->out.y * 15, from.z});
        if (!floor || std::abs(*floor - feet.z) > 90) return;
        const auto edge = EdgeOf(cast, *face, *floor);
        if (!edge) return;
        for (const auto& other : edges)
            if (std::hypot(other.foot.x - edge->foot.x, other.foot.y - edge->foot.y) < 25 && Dot(other.along, edge->along) > 0.8)
                return;
        edges.push_back(*edge);
    }

    void TryLow(const Cast& cast, Vec from, int i) {
        if (lows.size() >= 10) return;
        const auto face = FaceAt(cast, from, Way(i), Unit(Way(i + 1) - Way(i)));
        if (!face) return;
        for (const auto& other : lows) {
            const Vec span = other.to - other.from, to = face->at - other.from;
            const double t = std::clamp((to.x * span.x + to.y * span.y) / std::max(1.0, span.x * span.x + span.y * span.y), 0.0, 1.0);
            if (std::hypot(to.x - span.x * t, to.y - span.y * t) < 20 && Dot(other.out, face->out) > 0.8) return;
        }
        const auto floor = Floor(cast, {face->at.x + face->out.x * 15, face->at.y + face->out.y * 15, from.z + 20});
        if (!floor || std::abs(*floor - feet.z) > 90) return;
        if (const auto low = LowOf(cast, *face, *floor)) lows.push_back(*low);
    }

    void Step(const Cast& cast, int rays) {
        const Vec chest = feet + Vec{0, 0, kChest}, knee = feet + Vec{0, 0, kLow};
        for (int k = 0; k < rays && !Done(); ++k, ++next) {
            const Vec way = Way(next);
            const auto high = cast(chest, chest + way * kSight);
            const double there = high.value_or(kSight);
            if (lastAt && std::abs(there - *lastAt) > 60) {
                if (*lastAt < there) TryEdge(cast, chest, next - 1, 1);
                else TryEdge(cast, chest, next, -1);
            }
            if (!firstAt) firstAt = there;
            lastAt = there;
            if (next == kWays - 1 && std::abs(*firstAt - there) > 60) {
                if (there < *firstAt) TryEdge(cast, chest, next, 1);
                else TryEdge(cast, chest, kWays, -1);
            }
            const auto low = cast(knee, knee + way * kSight);
            if (!low) continue;
            const Vec over = feet + Vec{0, 0, kTall + 7};
            const auto above = cast(over, over + way * kSight);
            if (!above || *above > *low + 25) TryLow(cast, knee, next);
        }
    }
};

// A box against a wall or low thing: the eight corners, the foot first, going round.
inline std::array<Vec, 8> Box(Vec middle, Vec along, Vec out, double deep, double tall) {
    const Vec a = along * (kBodyWide / 2), front = out * 2.0, there = out * (2.0 + deep), up{0, 0, tall};
    const Vec one = middle - a + front, two = middle + a + front, three = middle + a + there, four = middle - a + there;
    return {one, two, three, four, one + up, two + up, three + up, four + up};
}
// Where along a line the middle of a box goes, `share` of the way along it, kept so the box does not hang off the ends.
inline Vec Along(Vec from, Vec to, double share) {
    const double length = Length(to - from);
    if (length <= kBodyWide) return (from + to) * 0.5;
    const double s = std::clamp(share * length, kBodyWide / 2, length - kBodyWide / 2);
    return from + Unit(to - from) * s;
}
}
