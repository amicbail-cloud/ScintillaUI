#pragma once
// What the enemy panel says: words for temperament and activity, how long it has gone on, which enemy is under the
// crosshair, and the message sent to the page. No game types, so it can be tested.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Scintilla::Enemy {

// A temperament figure as a word and what the game does with it; no word for a figure outside the game's range.
struct Trait { const char* word = nullptr; const char* means = ""; };

inline Trait Bravery(int v) {
    static constexpr Trait kAll[] = {{"Cowardly", "always runs"}, {"Cautious", "runs unless stronger"},
        {"Average", "runs if outmatched"}, {"Brave", "runs only if badly outmatched"}, {"Foolhardy", "never runs"}};
    return v >= 0 && v < 5 ? kAll[v] : Trait{};
}

inline Trait Aggression(int v) {
    static constexpr Trait kAll[] = {{"Unaggressive", "won't start a fight"}, {"Aggressive", "attacks enemies on sight"},
        {"Very aggressive", "attacks neutrals too"}, {"Frenzied", "attacks anyone"}};
    return v >= 0 && v < 4 ? kAll[v] : Trait{};
}

inline Trait Assistance(int v) {
    static constexpr Trait kAll[] = {{"Nobody", "fights alone"}, {"Allies", "not mere friends"},
        {"Friends and allies", ""}};
    return v >= 0 && v < 3 ? kAll[v] : Trait{};
}

enum class Kind { Fight, Search, Calm, Rest, Down };

struct Facts {
    int combat = -1;          // the game's combat state: 0 none, 1 fighting, 2 searching; -1 when it cannot be asked
    bool inCombat = false;
    bool onPlayer = false;    // the player is who they are after
    std::string foe;          // whoever else they are after
    int sit = 0;              // the game's sit and sleep state, 0 to 8
    bool down = false, knocked = false;
    double speed = 0;         // game units a second
};

struct Doing { std::string key, title; Kind kind = Kind::Calm; };

inline std::string Upper(std::string text) {
    for (auto& c : text)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return text;
}

inline Doing Describe(const Facts& f) {
    if (f.down) return {"down", "DOWN", Kind::Down};
    if (f.knocked) return {"knocked", "KNOCKED DOWN", Kind::Down};
    if (f.combat == 2) return {"search", f.onPlayer ? "SEARCHING FOR YOU" : "SEARCHING", Kind::Search};
    if (f.combat == 1 || (f.combat < 0 && f.inCombat)) {
        if (f.onPlayer) return {"fight", "FIGHTING YOU", Kind::Fight};
        if (!f.foe.empty()) return {"fight-other", "FIGHTING " + Upper(f.foe), Kind::Fight};
        return {"combat", "IN COMBAT", Kind::Fight};
    }
    if (f.sit == 7) return {"asleep", "ASLEEP", Kind::Rest};
    if (f.sit == 5 || f.sit == 6) return {"bed", "GOING TO SLEEP", Kind::Rest};
    if (f.sit == 8) return {"waking", "WAKING UP", Kind::Rest};
    if (f.sit == 3) return {"sitting", "SITTING", Kind::Rest};
    if (f.sit == 1 || f.sit == 2) return {"sit", "SITTING DOWN", Kind::Rest};
    if (f.sit == 4) return {"rise", "GETTING UP", Kind::Calm};
    if (f.speed >= 220.0) return {"run", "RUNNING", Kind::Calm};
    if (f.speed >= 25.0) return {"walk", "WALKING", Kind::Calm};
    return {"stand", "STANDING", Kind::Calm};
}

inline std::string Clock(double seconds) {
    const int all = static_cast<int>(std::max(0.0, seconds));
    char out[24];
    std::snprintf(out, sizeof(out), "%d:%02d", all / 60, all % 60);
    return out;
}

// The time of day a routine is over, from when it starts and how many minutes it runs; nothing when it has no end.
inline std::optional<std::string> RoutineEnd(int hour, int minute, int duration) {
    if (hour < 0 || hour > 23 || duration <= 0 || duration >= 24 * 60) return std::nullopt;
    const int end = (hour * 60 + std::clamp(minute, 0, 59) + duration) % (24 * 60);
    char out[16];
    std::snprintf(out, sizeof(out), "%02d:%02d", end / 60, end % 60);
    return std::string(out);
}

// How long each enemy has been doing what it is doing, and how long searches have lasted before being given up.
class Watch {
public:
    struct Since { double seconds = 0; bool fromStart = false; };

    // Call often with what each one is doing now. Returns how long that has been so.
    Since Note(std::uint32_t id, const Doing& doing, double now) {
        auto [it, fresh] = all.try_emplace(id, Seen{doing.key, now, now, false});
        auto& seen = it->second;
        if (!fresh && now - seen.last > kLostAfter) seen = {doing.key, now, now, false};  // not watched in between
        else if (seen.key != doing.key) {
            // A search watched from its start that ends back at ease was given up.
            if (seen.key == "search" && seen.fromStart && (doing.kind == Kind::Calm || doing.kind == Kind::Rest) &&
                now - seen.since >= 3.0) {
                searches.push_back(now - seen.since);
                if (searches.size() > 12) searches.erase(searches.begin());
            }
            seen.key = doing.key;
            seen.since = now;
            seen.fromStart = !fresh;
        }
        seen.last = now;
        return {now - seen.since, seen.fromStart};
    }

    // What searches seen so far have averaged; nothing until one has run its course.
    std::optional<double> TypicalSearch() const {
        if (searches.empty()) return std::nullopt;
        double total = 0;
        for (const double s : searches) total += s;
        return total / static_cast<double>(searches.size());
    }

    void Forget(double now) {
        std::erase_if(all, [now](const auto& entry) { return now - entry.second.last > 60.0; });
    }
    void Clear() { all.clear(); }

private:
    static constexpr double kLostAfter = 2.0;
    struct Seen { std::string key; double since = 0, last = 0; bool fromStart = false; };
    std::map<std::uint32_t, Seen> all;
    std::vector<double> searches;
};

// A figure on the screen, in shares of its width and height: a line from feet to head, and half its width as a share
// of the height.
struct Shape { std::uint32_t id = 0; double footX = 0, footY = 0, headX = 0, headY = 0, half = 0, distance = 0; };

// The nearest of those the middle of the screen is on.
inline std::optional<std::uint32_t> Crosshair(const std::vector<Shape>& shapes, double aspect) {
    std::optional<std::uint32_t> best;
    double nearest = 1e18;
    for (const auto& s : shapes) {
        const double ax = (s.footX - 0.5) * aspect, ay = s.footY - 0.5;
        const double bx = (s.headX - 0.5) * aspect, by = s.headY - 0.5;
        const double x = bx - ax, y = by - ay, length = x * x + y * y;
        const double t = length > 1e-12 ? std::clamp(-(ax * x + ay * y) / length, 0.0, 1.0) : 0.0;
        if (std::hypot(ax + x * t, ay + y * t) <= s.half + 0.015 && s.distance < nearest) {
            nearest = s.distance;
            best = s.id;
        }
    }
    return best;
}

struct Card {
    bool right = false, locked = false;
    double solid = 0.65, size = 1.0;
    std::string name, sub, title, since, note, left;
    Kind kind = Kind::Calm;
    int meters = 0, health = 0, maxHealth = 0;
    std::vector<std::pair<std::string, int>> limbs, resists, special;  // a limb at 0 is crippled
    std::vector<std::array<std::string, 3>> temper;                    // what, the word, what it means
};

inline std::string Quote(std::string_view text) {
    std::string out = "\"";
    for (const unsigned char c : text) {
        if (c == '"' || c == '\\') out += '\\', out += static_cast<char>(c);
        else if (c < 0x20) out += ' ';
        else out += static_cast<char>(c);
    }
    return out + "\"";
}

inline std::string Json(const Card& card) {
    static constexpr const char* kKinds[] = {"fight", "search", "calm", "rest", "down"};
    const auto number = [](double v) {
        char out[32];
        std::snprintf(out, sizeof(out), "%.2f", v);
        return std::string(out);
    };
    const auto pairs = [](const std::vector<std::pair<std::string, int>>& list) {
        std::string out = "[";
        for (const auto& [name, value] : list)
            out += (out.size() > 1 ? "," : "") + ("[" + Quote(name) + "," + std::to_string(value) + "]");
        return out + "]";
    };
    std::string temper = "[";
    for (const auto& t : card.temper)
        temper += (temper.size() > 1 ? "," : "") + ("[" + Quote(t[0]) + "," + Quote(t[1]) + "," + Quote(t[2]) + "]");
    temper += "]";
    return "{\"right\":" + std::string(card.right ? "true" : "false") + ",\"locked\":" + (card.locked ? "true" : "false") +
        ",\"solid\":" + number(card.solid) + ",\"size\":" + number(card.size) + ",\"name\":" + Quote(card.name) +
        ",\"sub\":" + Quote(card.sub) + ",\"title\":" + Quote(card.title) + ",\"since\":" + Quote(card.since) +
        ",\"note\":" + Quote(card.note) + ",\"left\":" + Quote(card.left) + ",\"kind\":" +
        Quote(kKinds[static_cast<int>(card.kind)]) + ",\"m\":" + std::to_string(card.meters) + ",\"hp\":" +
        std::to_string(card.health) + ",\"max\":" + std::to_string(card.maxHealth) + ",\"limbs\":" + pairs(card.limbs) +
        ",\"res\":" + pairs(card.resists) + ",\"special\":" + pairs(card.special) + ",\"temper\":" + temper + "}";
}

}
