#include "PluginState.h"
#include "Cover.h"
#include "LockOn.h"
#include "CoverCore.h"
#include "PoseCore.h"
#include "Live.h"

namespace Scintilla::Plugin {
namespace {
using namespace Scintilla::Cover;

bool wanted = true, shown = false, leaning = false, fired = false;
double edgeX = 0, edgeY = 0, heldHeading = 0;
RE::NiPoint3 heldPlace;

// The drawn character as the game had it, and as it was left, so a move is never stacked on a move.
RE::NiAVObject* moved = nullptr;
RE::NiPoint3 gameAt, ourAt;
RE::NiMatrix3 gameTurn, ourTurn;
int convention = -1;  // whether stored rotations are transposed; learnt from the character's own heading
bool checked = false;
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
void ShowEdge(const RE::NiCamera& camera, const RE::PlayerCharacter& player, double blend) {
    const auto& at = player.data.location;
    const double x = edgeX, y = edgeY;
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
void NoteShot(RE::PlayerCharacter& player, double heading, bool attacking) {
    if (attacking && !fired && leaning && shots < 60) {
        ++shots;
        auto* model = player.Get3D();
        if (const auto* node = model ? model->GetObjectByName("ProjectileNode") : nullptr) {
            const auto& a = player.data.location;
            const auto& b = node->world.translate;
            spdlog::info("Cover: shot leaves {:.0f} right of the character (leaning {:.0f})",
                (b.x - a.x) * std::cos(heading) - (b.y - a.y) * std::sin(heading), peek.Offset());
        } else
            spdlog::info("Cover: shot fired, no muzzle node found");
    }
    fired = attacking;
}

bool Same(const RE::NiMatrix3& a, const RE::NiMatrix3& b) {
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            if (a.entry[i][j] != b.entry[i][j]) return false;
    return true;
}

// Puts the character back where the game had it, for whatever it has not already rewritten itself.
void RestoreBody(const RE::NiAVObject* model) {
    if (moved && moved == model) {
        if (moved->local.translate == ourAt) moved->local.translate = gameAt;
        if (Same(moved->local.rotate, ourTurn)) moved->local.rotate = gameTurn;
        RE::NiUpdateData update;
        moved->Update(update);
    }
    moved = nullptr;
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
        RestoreBody(player.Get3D());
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
    const auto pad = Scintilla::Live::ReadPadAim();
    const bool aiming = pad.aim || (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0 ||
        gun == RE::GUN_STATE::kSighted || gun == RE::GUN_STATE::kFireSighted;
    // Walking away or swinging right round lets go of the corner even while still aiming.
    if (peek.Held() && (std::hypot(at.x - heldPlace.x, at.y - heldPlace.y) > 45.0 ||
            std::abs(std::remainder(heading - heldHeading, 2.0 * std::numbers::pi)) > 1.3)) {
        peek.Drop();
        latest.reset();
    }
    const bool was = peek.Held();
    peek.Step(latest, aiming, dt);
    if (!peek.Held() && peek.Near()) {
        // Where the edge stands in the world.
        const auto& c = *peek.Near();
        edgeX = at.x + std::cos(heading) * c.side * c.edge + std::sin(heading) * c.wall;
        edgeY = at.y - std::sin(heading) * c.side * c.edge + std::cos(heading) * c.wall;
    } else if (peek.Held() && !was) {
        const auto& c = *peek.Near();
        edgeX = at.x + std::cos(heading) * c.side * c.edge + std::sin(heading) * c.wall;
        edgeY = at.y - std::sin(heading) * c.side * c.edge + std::cos(heading) * c.wall;
        heldPlace = at;
        heldHeading = heading;
        spdlog::info("Cover: leaning {} (edge {:.0f} to the side, wall {:.0f} ahead)",
            c.side > 0 ? "right" : "left", c.edge, c.wall);
    }
    leaning = peek.Held();
    NoteShot(player, heading, pad.attack || (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);

    if (peek.Near() && !Scintilla::Live::LatestNativeHud().hidden)
        ShowEdge(*view, player, peek.Blend());
    else
        Hide();
}

// The whole character is moved and tilted, so arms and weapon stay exactly as the game posed them.
void ShiftBody() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* model = player ? player->Get3D() : nullptr;
    if (!model) { moved = nullptr; return; }
    const double heading = player->data.angle.z, s = std::sin(heading);
    const bool ours = moved == model && model->local.translate == ourAt;
    // The game may rewrite either one without the other.
    const RE::NiMatrix3 plain = moved == model && Same(model->local.rotate, ourTurn) ? gameTurn : model->local.rotate;
    if (std::abs(s) > 0.3) convention = std::abs(plain.entry[0][1] - s) > std::abs(plain.entry[0][1] + s) ? 1 : 0;
    const double blend = peek.Blend();
    if (blend <= 0) {
        RestoreBody(model);
        return;
    }
    if (moved == model && !ours && !checked) {
        checked = true;
        spdlog::info("Cover: the game places the character again each frame");
    }
    gameAt = ours ? gameAt : model->local.translate;
    gameTurn = plain;

    using namespace Scintilla::Pose;
    const double tilt = convention < 0 ? 0.0 : peek.Side() * blend * 0.17;
    const double height = player->IsSneaking() ? 70.0 : 105.0;
    // The tilt carries the gun part of the way; the move makes up the rest.
    const double across = peek.Side() * std::fmax(0.0, std::abs(peek.Offset()) - std::abs(std::sin(tilt)) * height);
    const Vec by = Right(heading) * across;
    ourAt = {static_cast<float>(gameAt.x + by.x), static_cast<float>(gameAt.y + by.y), gameAt.z};
    Mat stored{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) stored[i][j] = gameTurn.entry[i][j];
    const Mat turned = Turned(stored, AboutAxis(Forward(heading), tilt), convention == 1);
    model->local.translate = ourAt;
    model->local.rotate = gameTurn;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) model->local.rotate.entry[i][j] = static_cast<float>(turned[i][j]);
    ourTurn = model->local.rotate;
    moved = model;
    RE::NiUpdateData update;
    model->Update(update);
}

CoverLean CurrentLean() { return {peek.Side(), peek.Blend(), peek.Offset()}; }

void ResetCover() {
    peek.Reset();
    latest.reset();
    leaning = fired = checked = false;
    moved = nullptr;
    shots = 0;
    Hide();
}
}
