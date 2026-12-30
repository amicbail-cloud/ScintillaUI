#include "PluginState.h"
#include "Damage.h"
#include "LockOn.h"
#include "Select.h"
#include "Live.h"
#include "../../src/DamageHits.h"

namespace Scintilla::Plugin {
namespace {
std::atomic<bool> numbers{true};
int sizePercent = 33;
ULONGLONG showingUntil = 0;
constexpr ULONGLONG kShownMs = 1800;  // a little longer than the page takes to fade one out

// ScintillaUI draws the same numbers. Where it is doing so, one set is enough.
bool OtherDraws() {
    const auto module = GetModuleHandleW(L"ScintillaUI.dll");
    if (!module) return false;
    const auto draws = reinterpret_cast<bool (*)()>(GetProcAddress(module, "ScintillaDrawsDamage"));
    return draws && draws();
}

void Draw(const Scintilla::Damage::Pending& hit) {
    if (!numbers || !session || !domReady || !ViewValid() || BlockingMenu() || OtherDraws() ||
        Scintilla::Live::LatestNativeHud().hidden) return;
    const auto message = Scintilla::Damage::Build(hit, sizePercent);
    if (!message) return;
    showingUntil = GetTickCount64() + kShownMs;
    api->Show(g_view);
    api->InteropCall(g_view, "hudDamage", message->c_str());
}

class HitWatch : public RE::BSTEventSink<RE::TESHitEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent& event, RE::BSTEventSource<RE::TESHitEvent>*) override {
        try {
            // The first few hits of any kind are noted: if none show while ScintillaUI draws numbers, this plugin is
            // not being told about hits at all.
            static std::atomic<int> seen{0};
            if (seen.fetch_add(1) < 10)
                spdlog::info("Damage: hit event, by player {}, hit data {}, total {:.1f}",
                    event.cause.get() == RE::PlayerCharacter::GetSingleton(), event.usesHitData,
                    event.usesHitData ? event.hitData.totalDamage : 0.0F);
            if (numbers)
                if (const auto hit = Scintilla::Damage::Read(event)) Later([copy = *hit] { Draw(copy); });
        } catch (...) {}
        return RE::BSEventNotifyControl::kContinue;
    }
} hitWatch;
}

void InstallDamage() {
    static bool hooked = false;
    if (hooked) return;
    if (auto* hits = RE::TESHitEvent::GetEventSource()) {
        hits->RegisterSink(&hitWatch);
        hooked = true;
    }
    spdlog::info("Damage: {}", hooked ? "watching hits" : "the game's hit events were not found");
}

void ConfigureDamage(const Scintilla::Ini& defaults, const Scintilla::Ini& changes) {
    const auto choice = [&](const char* key, int fallback) {
        for (const auto* ini : {&defaults, &changes})
            if (const auto it = ini->find(key); it != ini->end()) fallback = it->second;
        return fallback;
    };
    numbers = choice("bDamageNumbers", 1) != 0;
    sizePercent = std::clamp(choice("iDamageNumberSize", 33), 33, 200);
}

bool DamageShowing() { return showingUntil != 0 && GetTickCount64() < showingUntil; }

void ClearDamage() {
    if (!showingUntil) return;
    showingUntil = 0;
    if (!domReady || !ViewValid()) return;
    api->InteropCall(g_view, "hudDamage", "null");
    if (!MarkerShowing() && !CirclesShowing()) api->Hide(g_view);
}

void DamageStep() {
    if (showingUntil && (GetTickCount64() >= showingUntil || BlockingMenu())) ClearDamage();
}
}
