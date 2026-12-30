#pragma once
// Floating damage numbers: the parts that need no game, so they can be tested on their own. Both plugins use this.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace Scintilla::Damage {
// The number shown for one hit: what came off health, or the hit's total where the game gives no health figure.
// Zero means nothing to show.
inline int Shown(double health, double total) {
    const double amount = health > 0 ? health : total;
    if (!std::isfinite(amount) || amount < 0.05) return 0;
    return static_cast<int>(std::clamp<long>(std::lround(amount), 1, 999999));
}

// The effect drawn round a number, from the weapon's and ammunition's names. English names only, as for the weapon
// name effects. The first match wins, so the more particular words come first. Empty is a plain white number.
inline std::string_view Look(std::string_view words) {
    std::string lower(words);
    for (auto& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    struct Rule { std::string_view word, look; };
    static constexpr Rule rules[] = {
        {"incendiary", "fire"}, {"flamer", "fire"}, {"molotov", "fire"},
        {"cryo", "frost"}, {"freez", "frost"},
        {"electrif", "shock"}, {"tesla", "shock"}, {"shock", "shock"},
        {"poison", "poison"},
        {"wounding", "bleed"}, {"ripper", "bleed"},
        {"plasma", "plasma"},
        {"irradiat", "radiation"}, {"gamma", "radiation"}, {"radium", "radiation"},
        {"explosive", "blast"}, {"fat man", "blast"}, {"missile", "blast"}, {"mini nuke", "blast"},
        {"laser", "laser"}};
    for (const auto& rule : rules)
        if (lower.find(rule.word) != std::string::npos) return rule.look;
    return {};
}

struct Screen { double x, y; };

// Where a point in the world falls on screen, as shares of its width and height, from the camera's world-to-screen
// matrix. Nothing when it is behind the camera or well off the picture.
template <class Matrix>
std::optional<Screen> Project(const Matrix& m, double x, double y, double z) {
    const auto row = [&](int i) { return m[i][0] * x + m[i][1] * y + m[i][2] * z + m[i][3]; };
    const double depth = row(3);
    if (!(depth > 1e-4)) return std::nullopt;
    const Screen at{(row(0) / depth + 1.0) / 2.0, (1.0 - row(1) / depth) / 2.0};
    if (!(at.x > -0.05 && at.x < 1.05 && at.y > -0.05 && at.y < 1.05)) return std::nullopt;
    return at;
}

// What the page is sent for one number.
inline std::string Message(const Screen& at, int amount, std::string_view look, bool critical, int sizePercent) {
    return std::format("{{\"x\":{:.4f},\"y\":{:.4f},\"n\":{},\"fx\":\"{}\",\"crit\":{},\"s\":{}}}",
        at.x, at.y, amount, look, critical ? 1 : 0, std::clamp(sizePercent, 50, 200));
}
}
