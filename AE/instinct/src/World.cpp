#include "PluginState.h"
#include "World.h"
#include "WorldZones.h"
#include <random>

namespace Scintilla::Plugin {
namespace {
namespace World = Scintilla::World;

constexpr std::uint32_t kCoSaveId = 0x57535449;  // "WSTI"
constexpr std::uint32_t kWorldRecord = 0x574F524C;  // "WORL"
constexpr std::uint32_t kWorldVersion = 1;
constexpr std::size_t kCount = std::size(World::kZones);
using Flag = RE::ENCOUNTER_ZONE_DATA::FLAG;

struct Held {
    RE::BGSEncounterZone* zone = nullptr;
    std::int8_t min = 0, max = 0;     // as the game had them, to be put back
    bool matchBelow = false;
    std::uint16_t told = 0;           // the level last written to the log
};

std::mutex lock;
World::Settings settings;
std::uint32_t seed = 0;  // 0 until a character is loaded: the zones are then left alone
std::array<Held, kCount> held;
bool found = false;
std::string lastSaid;

void Find() {
    if (found) return;
    std::size_t missing = 0;
    for (std::size_t i = 0; i < kCount; ++i) {
        auto* zone = RE::TESForm::GetFormByID<RE::BGSEncounterZone>(World::kZones[i].id);
        if (!zone) { ++missing; continue; }
        held[i] = {zone, zone->data.minLevel, zone->data.maxLevel, zone->data.flags.all(Flag::kMatchPCBelowMin), 0};
    }
    if (missing == kCount) return;  // the game's data is not in yet
    found = true;
    if (missing) spdlog::warn("One World: {} of {} zones were not found", missing, kCount);
}

void Apply() {
    Find();
    if (!found) return;
    int bands[World::kBands + 1] = {};
    int left = 0;
    for (std::size_t i = 0; i < kCount; ++i) {
        auto& h = held[i];
        if (!h.zone) continue;
        const auto level = seed ? World::Decide(World::kZones[i], seed, settings) : World::Level{};
        auto& data = h.zone->data;
        if (level.band < 0) {
            data.minLevel = h.min;
            data.maxLevel = h.max;
            if (h.matchBelow) data.flags.set(Flag::kMatchPCBelowMin);
            ++left;
            continue;
        }
        data.minLevel = static_cast<std::int8_t>(std::clamp(level.min, 1, 127));
        data.maxLevel = static_cast<std::int8_t>(std::clamp(level.max, 1, 127));
        // With this set the game would bring the zone down to meet a weaker player, which is the thing not wanted.
        data.flags.reset(Flag::kMatchPCBelowMin);
        ++bands[level.band];
    }
    const auto say = std::format("One World: seed {}, roll {}, quest ladder {}: {} cleared, {} rough, {} dangerous, {} deadly, "
        "{} quest stages, {} left as the game has them", seed, settings.on ? "on" : "off", settings.ladder ? "on" : "off",
        bands[0], bands[1], bands[2], bands[3], bands[4], left);
    if (say != lastSaid) spdlog::info("{}", lastSaid = say);
}

void F4SEAPI OnRevert(const F4SE::SerializationInterface*) {
    Guard([] {
        std::scoped_lock guard(lock);
        seed = 0;
        for (auto& h : held) h.told = 0;
        Apply();
    });
}

void F4SEAPI OnSave(const F4SE::SerializationInterface* serialization) {
    Guard([serialization] {
        std::scoped_lock guard(lock);
        if (seed && !serialization->WriteRecord(kWorldRecord, kWorldVersion, &seed, sizeof(seed)))
            spdlog::warn("One World: could not keep this character's world in the co-save");
    });
}

void F4SEAPI OnLoad(const F4SE::SerializationInterface* serialization) {
    Guard([serialization] {
        std::scoped_lock guard(lock);
        std::uint32_t type = 0, version = 0, length = 0;
        while (serialization->GetNextRecordInfo(type, version, length)) {
            std::uint32_t kept = 0;
            if (type != kWorldRecord || version != kWorldVersion || length != sizeof(kept)) continue;
            if (serialization->ReadRecordData(&kept, sizeof(kept)) == sizeof(kept)) seed = kept;
        }
        Apply();
    });
}
}

void RegisterWorldSave() {
    const auto* serialization = F4SE::GetSerializationInterface();
    if (!serialization) {
        spdlog::warn("One World: no co-save, so a world would not last past a reload. It stays off");
        return;
    }
    serialization->SetUniqueID(kCoSaveId);
    serialization->SetRevertCallback(OnRevert);
    serialization->SetSaveCallback(OnSave);
    serialization->SetLoadCallback(OnLoad);
}

void ConfigureWorld(const Scintilla::Ini& defaults, const Scintilla::Ini& changes) {
    std::scoped_lock guard(lock);
    const auto choice = [&](const std::string& key, int fallback) {
        if (const auto it = changes.find(key); it != changes.end()) return it->second;
        if (const auto it = defaults.find(key); it != defaults.end()) return it->second;
        return fallback;
    };
    World::Settings s;
    s.on = choice("bSectionWorld", 1) != 0;
    s.ladder = choice("bWorldQuest", 0) != 0;
    s.nearDistance = choice("iWorldNearDistance", s.nearDistance);
    s.farDistance = choice("iWorldFarDistance", s.farDistance);
    s.startRadius = choice("iWorldStartRadius", s.startRadius);
    s.stopRadius = choice("iWorldStopRadius", s.stopRadius);
    constexpr const char* rows[] = {"Near", "Mid", "Far"};
    constexpr const char* bands[] = {"Cleared", "Rough", "Dangerous", "Deadly"};
    for (int row = 0; row < 3; ++row)
        for (int band = 0; band < World::kBands; ++band)
            s.odds[row][band] = choice(std::string("iWorld") + rows[row] + bands[band], s.odds[row][band]);
    for (int band = 0; band < World::kBands; ++band) {
        s.low[band] = choice(std::string("iWorld") + bands[band] + "Min", s.low[band]);
        s.high[band] = choice(std::string("iWorld") + bands[band] + "Max", s.high[band]);
    }
    constexpr const char* stages[] = {"Concord", "Vault114", "FortHagen", "Virgil", "Greenetech", "Institute", "Finale"};
    for (int i = 0; i < World::kStages; ++i) s.stage[i] = choice(std::string("iQuest") + stages[i], s.stage[i]);
    settings = s;
    Apply();
}

void WorldStarted(bool newGame) {
    std::scoped_lock guard(lock);
    if (!F4SE::GetSerializationInterface()) return;
    if (newGame || !seed) {
        std::random_device device;
        seed = device() | 1u;
        spdlog::info("One World: a new world rolled for this character");
    }
    Apply();
}

void WorldReport() {
    std::scoped_lock guard(lock);
    if (!found || !seed) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    const int level = player->GetLevel();
    int said = 0, more = 0, outside = 0;
    for (std::size_t i = 0; i < kCount; ++i) {
        auto& h = held[i];
        if (!h.zone) continue;
        const auto now = h.zone->gameData.zoneLevel;
        if (!now || now == h.told) continue;
        h.told = now;
        const int low = h.zone->data.minLevel, high = h.zone->data.maxLevel;
        outside += now < low || (high > 0 && now > high);
        if (said >= 25) { ++more; continue; }
        ++said;
        spdlog::info("One World: {} is held by the game at level {}; ours is {} to {}; you are level {}",
            World::kZones[i].edid, now, low, high, level);
    }
    if (more || outside)
        spdlog::info("One World: {} more zones not listed; {} of those held are outside our range (visited before, "
            "or the game works them another way)", more, outside);
}
}
