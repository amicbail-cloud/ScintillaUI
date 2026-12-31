#pragma once
// The body as a handful of rounded shapes round its bones, sized from what is actually worn, and how far a hand has to
// be moved so that it, and what it holds, stay out of them and out of the wall. No game types: tested on its own.
#include "TouchCore.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

namespace Scintilla::Body {
using Pose::Vec, Pose::Dot, Pose::Length, Pose::Cross, Pose::Unit;

enum Part { kHead, kNeck, kChest, kBelly, kUpperArmLeft, kUpperArmRight, kThighLeft, kThighRight, kParts };
inline constexpr const char* kPartNames[kParts]{"head", "neck", "chest", "belly", "left arm", "right arm", "left thigh",
    "right thigh"};

// How far a part reaches from its bone to the side, to the front and to the back.
struct Size { double side = 0, front = 0, back = 0; };
using Sizes = std::array<Size, kParts>;
// With nothing on. Gear only ever adds to these, and no more than kMostGear.
inline constexpr Sizes kBare{{{6.5, 7, 7}, {4, 4, 4}, {11.5, 8, 7}, {10, 7.5, 7}, {4, 4, 4}, {4, 4, 4}, {6, 6, 6},
    {6, 6, 6}}};
inline constexpr double kMostGear = 12.0;

// A part as it is now: from one end to the other, and which way its front and side face.
struct Capsule {
    Vec a, b, front{0, 1, 0}, right{1, 0, 0};
    Size size;
};

inline Capsule Make(Vec a, Vec b, Vec facing, Size size) {
    const Vec axis = Unit(b - a, {0, 0, 1});
    const Vec front = Unit(facing - axis * Dot(facing, axis), std::abs(axis.y) < 0.9 ? Vec{0, 1, 0} : Vec{0, 0, 1});
    return {a, b, front, Unit(Cross(front, axis), {1, 0, 0}), size};
}

struct Offset { double x = 0, y = 0, z = 0; Vec from; };  // to the side, to the front, past an end; from the bone line

inline Offset From(const Capsule& c, Vec p) {
    const Vec span = c.b - c.a;
    const double length = Length(span);
    const Vec axis = length > 1e-6 ? span * (1.0 / length) : Vec{0, 0, 1};
    const double t = std::clamp(Dot(p - c.a, axis), 0.0, length);
    const Vec d = p - (c.a + axis * t);
    return {Dot(d, c.right), Dot(d, c.front), Dot(d, axis), d};
}

struct Press { double depth = 0; Vec way; };  // how far in, and the way out

// Whether something of radius `r` at `p` is inside a part.
inline std::optional<Press> Inside(const Capsule& c, Vec p, double r) {
    const auto o = From(c, p);
    const double side = c.size.side + r, face = (o.y >= 0 ? c.size.front : c.size.back) + r;
    const double cap = std::max(c.size.side, c.size.front) + r;
    const double k = std::sqrt(o.x * o.x / (side * side) + o.y * o.y / (face * face) + o.z * o.z / (cap * cap));
    if (k >= 1.0) return std::nullopt;
    const double away = Length(o.from);
    if (k < 1e-3 || away < 1e-3) return Press{c.size.front + r, c.front};
    return Press{away * (1.0 / k - 1.0), o.from * (1.0 / away)};
}

// The sizes of each part, taken from the points of what is worn.
class Fitter {
public:
    explicit Fitter(const std::array<Capsule, kParts>& bare) : parts(bare) {
        for (int i = 0; i < kParts; ++i) parts[i].size = kBare[i];
    }
    // One point of the skin or of the gear: it counts towards the part it is nearest, unless it is far from them all
    // (the tail of a coat, a cape).
    void Add(Vec p) {
        int best = -1;
        double nearest = 2.4;
        Offset at;
        for (int i = 0; i < kParts; ++i) {
            const auto o = From(parts[i], p);
            const auto& s = kBare[i];
            const double face = o.y >= 0 ? s.front : s.back;
            const double k = std::sqrt(o.x * o.x / (s.side * s.side) + o.y * o.y / (face * face) +
                o.z * o.z / (s.side * s.side));
            if (k < nearest) nearest = k, best = i, at = o;
        }
        if (best < 0 || std::abs(at.z) > 1.0) return;  // past an end says nothing about how thick the part is
        const auto& s = kBare[best];
        const double side = std::abs(at.x) / s.side, face = std::abs(at.y) / (at.y >= 0 ? s.front : s.back);
        if (side >= face) seen[best][0].push_back(std::abs(at.x));
        else seen[best][at.y >= 0 ? 1 : 2].push_back(std::abs(at.y));
        ++count;
    }
    std::size_t Count() const { return count; }
    Sizes Fit() {
        Sizes out = kBare;
        for (int i = 0; i < kParts; ++i) {
            double* to[3]{&out[i].side, &out[i].front, &out[i].back};
            for (int way = 0; way < 3; ++way) {
                auto& list = seen[i][way];
                if (list.size() < 12) continue;
                // Nearly the furthest: a single strap or spike should not push the hand right out.
                const auto at = list.begin() + static_cast<std::ptrdiff_t>((list.size() - 1) * 0.92);
                std::nth_element(list.begin(), at, list.end());
                *to[way] = std::clamp(*at, *to[way], *to[way] + kMostGear);
            }
        }
        return out;
    }
private:
    std::array<Capsule, kParts> parts;
    std::array<std::array<std::vector<double>, 3>, kParts> seen{};
    std::size_t count = 0;
};

// A few points that still cover the whole of a shape, ends and all: each is the one furthest from those already taken.
inline std::vector<Vec> Spread(const std::vector<Vec>& points, std::size_t most) {
    std::vector<Vec> out;
    if (points.empty() || most == 0) return out;
    std::vector<double> off(points.size(), 1e30);
    std::size_t next = 0;
    while (out.size() < most && out.size() < points.size()) {
        out.push_back(points[next]);
        double furthest = -1;
        for (std::size_t i = 0; i < points.size(); ++i) {
            const Vec d = points[i] - out.back();
            off[i] = std::min(off[i], Dot(d, d));
            if (off[i] > furthest) furthest = off[i], next = i;
        }
        if (furthest < 0.25) break;
    }
    return out;
}

// Something that must stay clear: where it is from the wrist, and how thick.
struct Bit { Vec from; double r = 1; };

struct Room {
    Vec forward{0, 1, 0}, outward{1, 0, 0};  // of the chest; outward is to the side of the arm being moved
    bool wall = false;
    Vec into, origin;                        // the way into the wall, and a place it is measured from
    double at = 0;                           // how far the wall is from there
    unsigned skip = 0;                       // parts to leave out, a bit each
};

inline constexpr double kMostMove = 24.0;

struct Cleared { Vec move; double left = 0; };  // how to move the wrist, and how far anything is still in

inline double Deepest(const std::vector<Bit>& bits, Vec wrist, const std::array<Capsule, kParts>& body,
    const Room& room, Vec* way = nullptr) {
    double deepest = 0;
    for (const auto& bit : bits) {
        const Vec p = wrist + bit.from;
        for (int i = 0; i < kParts; ++i) {
            if (room.skip & (1u << i)) continue;
            const auto press = Inside(body[i], p, bit.r);
            if (press && press->depth > deepest) {
                deepest = press->depth;
                if (way) *way = press->way;
            }
        }
    }
    return deepest;
}

// Moves a wrist until nothing it carries is inside the body or through the wall. The body is left forwards, sideways or
// downwards, never by going back through it, and never out into the wall.
inline Cleared Clear(const std::vector<Bit>& bits, Vec wrist, const std::array<Capsule, kParts>& body,
    const Room& room) {
    Vec move;
    for (int step = 0; step < 16; ++step) {
        Vec way;
        const double deep = Deepest(bits, wrist + move, body, room, &way);
        double through = 0;
        if (room.wall)
            for (const auto& bit : bits)
                through = std::max(through, Dot(wrist + move + bit.from - room.origin, room.into) + bit.r - room.at);
        if (deep < 0.25 && through < 0.25) break;
        if (deep >= 0.25) {
            Vec push = way * deep;
            if (const double back = Dot(push, room.forward); back < 0)
                push = push - room.forward * back + (room.forward + room.outward) * (-0.5 * back);
            if (room.wall)
                if (const double in = Dot(push, room.into); in > 0 && through > -1.0)
                    push = push - room.into * in + room.forward * in;
            move = move + push * 1.05;
        }
        if (room.wall) {
            double still = 0;
            for (const auto& bit : bits)
                still = std::max(still, Dot(wrist + move + bit.from - room.origin, room.into) + bit.r - room.at);
            move = move - room.into * still;
        }
        if (const double length = Length(move); length > kMostMove) move = move * (kMostMove / length);
    }
    return {move, Deepest(bits, wrist + move, body, room)};
}

// A two-byte number, as most of a mesh's points are kept.
inline float Half(std::uint16_t h) {
    const std::uint32_t sign = (h & 0x8000u) << 16, exponent = (h >> 10) & 0x1F, fraction = h & 0x3FF;
    if (exponent == 0) {
        const float tiny = static_cast<float>(fraction) * (1.0f / 16777216.0f);
        return sign ? -tiny : tiny;
    }
    const std::uint32_t bits = sign | (exponent == 31 ? 0x7F800000u | (fraction << 13)
                                                      : ((exponent + 112) << 23) | (fraction << 13));
    float out;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}
}
