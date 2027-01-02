#pragma once
// One World: what level each encounter zone is held at for one character. No game types.
// The zone map the rules were tried out on works the same figures the same way, so a seed gives the same world there.
#include <algorithm>
#include <cstdint>
#include <string>

namespace Scintilla::World {

inline constexpr int kBands = 4;   // Cleared, Rough, Dangerous, Deadly
inline constexpr int kStages = 7;  // Concord, Vault 114, Fort Hagen, Virgil, Greenetech, the Institute, the finale
inline constexpr int kStageSpread = 5;

struct Zone {
    std::uint32_t id;    // in Fallout4.esm
    const char* edid;
    float town;          // metres to the nearest place people live, -1 when it is not on the map
    float home;          // metres from Sanctuary
    float stop;          // metres to the nearest late quest stop
    bool safe, quest;
    int step;            // stage on the quest ladder, -1 for none
};

struct Settings {
    bool on = true;       // roll the zones
    bool ladder = false;  // hold the main quest places at rising levels
    int nearDistance = 200, farDistance = 500, startRadius = 450, stopRadius = 250;
    int odds[3][kBands] = {{70, 25, 5, 0}, {25, 40, 28, 7}, {5, 25, 45, 25}};  // near, between, far
    int low[kBands] = {1, 10, 25, 40}, high[kBands] = {10, 20, 35, 50};
    int stage[kStages] = {1, 12, 20, 28, 32, 35, 40};
};

// band: 0 to 3, kBands for a quest stage, -1 to leave the zone as the game has it.
struct Level { int band = -1, min = 0, max = 0; };

// A fixed number from 0 to 1 for this world and this zone.
inline double Chance(std::uint32_t seed, const char* zone) {
    std::uint32_t h = 2166136261u;
    for (const char c : std::to_string(seed) + ":" + zone) {
        h ^= static_cast<unsigned char>(c);
        h *= 16777619u;
    }
    h ^= h >> 15;
    h *= 2246822507u;
    h ^= h >> 13;
    h *= 3266489909u;
    h ^= h >> 16;
    return h / 4294967296.0;
}

inline Level Decide(const Zone& z, std::uint32_t seed, const Settings& s) {
    if (s.ladder && z.step >= 0 && z.step < kStages) return {kBands, s.stage[z.step], s.stage[z.step] + kStageSpread};
    if (!s.on) return {};
    double odds[kBands] = {100, 0, 0, 0};
    const bool start = z.home >= 0 && z.home <= s.startRadius;
    if (!z.safe && !start) {
        const int row = z.town < 0 ? 1 : z.town < s.nearDistance ? 0 : z.town < s.farDistance ? 1 : 2;
        double total = 0;
        for (int i = 0; i < kBands; ++i) total += std::max(s.odds[row][i], 0);
        for (int i = 0; i < kBands; ++i) odds[i] = total > 0 ? std::max(s.odds[row][i], 0) * 100 / total : (i == 0 ? 100 : 0);
        if (z.quest) {  // a main quest place is never Deadly
            odds[2] += odds[3];
            odds[3] = 0;
        }
        if (s.ladder && z.stop >= 0 && z.stop <= s.stopRadius) {  // closing on a late stage, nothing is Cleared
            odds[1] += odds[0];
            odds[0] = 0;
        }
    }
    double r = Chance(seed, z.edid) * (odds[0] + odds[1] + odds[2] + odds[3]);
    int band = 0;
    for (int i = 0; i < kBands; ++i) {
        r -= odds[i];
        if (r < 0) {
            band = i;
            break;
        }
    }
    return {band, s.low[band], std::max(s.low[band], s.high[band])};
}

}
