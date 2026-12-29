#include "PluginState.h"
#include "Cover.h"
#include "LockOn.h"
#include "CoverCore.h"
#include "Live.h"

namespace Scintilla::Plugin {
namespace {
using namespace Scintilla::Cover;

bool wanted = true, shown = false, leaning = false, fired = false;
Peek peek;
double wait = 0;
std::optional<Corner> latest;
unsigned shots = 0;

void Draw(const std::string& text) {
    if (!domReady || !ViewValid()) return;
    api->InteropCall(g_view, "hudCover", text.c_str());
}

void Hide() {
    if (shown) Draw("null");
    shown = false;
}

// The edge as a glowing line up the corner, drawn where the camera sees it.
void ShowEdge(const RE::NiCamera& camera, const RE::PlayerCharacter& player, double heading, const Corner& corner,
    double blend) {
    const double fx = std::sin(heading), fy = std::cos(heading), rx = std::cos(heading), ry = -std::sin(heading);
    const auto& at = player.data.location;
    const double x = at.x + rx * corner.side * corner.edge + fx * corner.wall;
    const double y = at.y + ry * corner.side * corner.edge + fy * corner.wall;
    const auto& m = camera.worldToCam;
    double ends[4];
    for (int i = 0; i < 2; ++i) {
        const double z = at.z + (i ? 130.0 : 45.0);
        const auto row = [&](int r) { return m[r][0] * x + m[r][1] * y + m[r][2] * z + m[r][3]; };
        const double depth = row(3);
        if (depth <= 1e-4) { Hide(); return; }
        ends[i * 2] = (row(0) / depth + 1.0) / 2.0;
        ends[i * 2 + 1] = (1.0 - row(1) / depth) / 2.0;
    }
    Draw(std::format("{{\"x1\":{:.4f},\"y1\":{:.4f},\"x2\":{:.4f},\"y2\":{:.4f},\"a\":{:.2f}}}", ends[0], ends[1],
        ends[2], ends[3], 0.45 + 0.55 * blend));
    shown = true;
}

// Where the shot will leave from, sideways of the character, so the log shows whether leaning moves it.
void NoteShot(RE::PlayerCharacter& player, double heading) {
    const auto gun = static_cast<RE::GUN_STATE>(player.gunState);
    const bool firing = gun == RE::GUN_STATE::kFire || gun == RE::GUN_STATE::kFireSighted;
    if (firing && !fired && shots < 60) {
        if (auto* model = player.Get3D())
            if (const auto* node = model->GetObjectByName("ProjectileNode")) {
                const auto& a = player.data.location;
                const auto& b = node->world.translate;
                ++shots;
                spdlog::info("Cover: shot leaves {:.0f} right of the character (leaning {:.0f})",
                    (b.x - a.x) * std::cos(heading) - (b.y - a.y) * std::sin(heading), peek.Offset());
            }
    }
    fired = firing;
}

}

void ConfigureCover(bool enabled) {
    wanted = enabled;
    spdlog::info("Cover: {}", wanted ? "on" : "off");
}

void CoverStep(RE::PlayerCharacter& player, float delta, bool menu) {
    if (menu) { Hide(); return; }
    const double dt = std::clamp<double>(delta, 0.0, 0.1);
    auto* camera = RE::PlayerCamera::GetSingleton();
    const auto* view = RE::Main::WorldRootCamera();
    const bool able = wanted && camera && view && camera->currentState &&
        camera->currentState->id.get() == RE::CameraStates::k3rdPerson && player.lifeState == 0 &&
        player.knockState == 0 && !player.inSyncAnim &&
        player.interactingState == static_cast<RE::INTERACTING_STATE>(0) && !player.IsSwimming() &&
        !RE::PowerArmor::ActorInPowerArmor(player) && player.GetWeaponMagicDrawn();
    if (!able) {
        peek.Reset();
        latest.reset();
        leaning = false;
        Hide();
        return;
    }
    const double x = view->worldToCam[0][0], y = view->worldToCam[0][1];
    if (!(std::hypot(x, y) > 1e-5)) return;
    const double heading = std::atan2(-y, x);
    const auto& at = player.data.location;

    if ((wait -= dt) <= 0) {
        wait = 0.05;
        const Point chest{at.x, at.y, at.z + (player.IsSneaking() ? 70.0 : 100.0)};
        latest = Find([&](const Point& a, const Point& b) {
            return Obstacle(player, {static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(a.z)},
                {static_cast<float>(b.x), static_cast<float>(b.y), static_cast<float>(b.z)});
        }, chest, heading);
    }
    const auto gun = static_cast<RE::GUN_STATE>(player.gunState);
    const bool aiming = Scintilla::Live::ReadPadAim().aim || (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0 ||
        gun == RE::GUN_STATE::kSighted || gun == RE::GUN_STATE::kFireSighted;
    peek.Step(latest, aiming, dt);
    if (aiming && peek.Near() && !leaning) {
        leaning = true;
        spdlog::info("Cover: leaning {} (edge {:.0f} to the side, wall {:.0f} ahead)",
            peek.Side() > 0 ? "right" : "left", peek.Near()->edge, peek.Near()->wall);
    } else if (!aiming || !peek.Near())
        leaning = false;
    NoteShot(player, heading);

    if (peek.Near() && !Scintilla::Live::LatestNativeHud().hidden)
        ShowEdge(*view, player, heading, *peek.Near(), peek.Blend());
    else
        Hide();
}

CoverLean CurrentLean() { return {peek.Side(), peek.Blend(), peek.Offset()}; }

void ResetCover() {
    peek.Reset();
    latest.reset();
    leaning = fired = false;
    shots = 0;
    Hide();
}
}
