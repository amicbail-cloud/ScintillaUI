#pragma once
// Floating damage numbers: reading the player's hits from the game. Include after F4SE, RE and spdlog.
#include "DamageCore.h"

namespace Scintilla::Damage {
struct Pending {
    double x = 0, y = 0, z = 0;
    float health = 0, total = 0;
    bool critical = false, explosion = false;
    const RE::TESForm* weapon = nullptr;
    const RE::TESForm* ammo = nullptr;
};

// A hit the player landed on someone, or nothing. Safe on any thread: it only copies out of the event.
inline std::optional<Pending> Read(const RE::TESHitEvent& event) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !event.usesHitData || event.cause.get() != player) return std::nullopt;
    if (!event.target || event.target.get() == player || !event.target->As<RE::Actor>()) return std::nullopt;
    const auto& data = event.hitData;
    Pending hit;
    hit.health = data.healthDamage;
    hit.total = data.totalDamage;
    if (Shown(hit.health, hit.total) == 0) return std::nullopt;
    // Where it struck is the first thing in the impact data, which the library keeps private.
    const auto* place = reinterpret_cast<const float*>(&data.impactData);
    hit.x = place[0];
    hit.y = place[1];
    hit.z = place[2];
    if (hit.x == 0 && hit.y == 0 && hit.z == 0) {
        hit.x = event.target->data.location.x;
        hit.y = event.target->data.location.y;
        hit.z = event.target->data.location.z + 100.0;
    }
    const auto flags = static_cast<std::uint32_t>(data.flags.underlying());
    hit.critical = flags & static_cast<std::uint32_t>(RE::HitData::Flag::kCritical);
    hit.explosion = flags & static_cast<std::uint32_t>(RE::HitData::Flag::kExplosion);
    hit.weapon = data.weapon.object;
    hit.ammo = reinterpret_cast<const RE::TESForm*>(data.ammo);
    return hit;
}

// The weapon's name as the player sees it, with its mods and legendary prefix, and the ammunition's. Main thread.
inline std::string Words(RE::PlayerCharacter& player, const Pending& hit) {
    std::string words;
    const auto add = [&](std::string_view name) {
        if (!name.empty()) words.append(name).append(" ");
    };
    if (hit.weapon) {
        add(RE::TESFullName::GetFullName(*hit.weapon));
        if (player.inventoryList) {
            auto& inventory = *player.inventoryList;
            RE::BSAutoReadLock lock{inventory.rwLock};
            for (auto& item : inventory.data) {
                if (item.object != hit.weapon) continue;
                std::uint32_t id = 0;
                for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++id)
                    if (stack->IsEquipped()) {
                        if (const char* name = item.GetDisplayFullName(id)) add(name);
                        break;
                    }
            }
        }
    }
    if (hit.ammo) add(RE::TESFullName::GetFullName(*hit.ammo));
    return words;
}

// The message for the page, or nothing when the hit is off screen. Main thread.
inline std::optional<std::string> Build(const Pending& hit, int sizePercent) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* camera = RE::Main::WorldRootCamera();
    if (!player || !camera) return std::nullopt;
    const auto at = Project(camera->worldToCam, hit.x, hit.y, hit.z);
    const auto words = Words(*player, hit);
    auto look = Look(words);
    if (look.empty() && hit.explosion) look = "blast";
    static int logged = 0;
    if (logged < 40) {
        ++logged;
        spdlog::info("Damage number: health {:.1f}, total {:.1f}, critical {}, look '{}', on screen {}, from '{}'",
            hit.health, hit.total, hit.critical, look, at.has_value(), words);
    }
    if (!at) return std::nullopt;
    return Message(*at, Shown(hit.health, hit.total), look, hit.critical, sizePercent);
}
}
