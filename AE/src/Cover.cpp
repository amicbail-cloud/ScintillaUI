#include "PluginState.h"
#include "Cover.h"
#include "CoverCore.h"
#include "PoseCore.h"
#include "Live.h"

namespace Scintilla::Plugin {
namespace {
using namespace Scintilla::Cover;

bool wanted = true, anchored = false, fired = false, stood = false;
double facing = 0;  // the camera's heading, which left and right go by

// The drawn character as the game had it, and as it was left, so a move is never stacked on a move.
RE::NiAVObject* moved = nullptr;
RE::NiPoint3 gameAt, ourAt;
RE::NiMatrix3 gameTurn, ourTurn;
int convention = -1;  // whether stored rotations are transposed; learnt from the character's own heading
bool checked = false;
Anchor anchor;
unsigned shots = 0;

// Where the shot will leave from, sideways of the character, so the log shows whether leaning moves it.
void NoteShot(RE::PlayerCharacter& player, double heading, bool attacking) {
    if (attacking && !fired && std::abs(anchor.Amount()) > 0.3 && shots < 60) {
        ++shots;
        auto* model = player.Get3D();
        if (const auto* node = model ? model->GetObjectByName("ProjectileNode") : nullptr) {
            const auto& a = player.data.location;
            const auto& b = node->world.translate;
            spdlog::info("Cover: shot leaves {:.0f} right of the character (leaning {:.0f})",
                (b.x - a.x) * std::cos(heading) - (b.y - a.y) * std::sin(heading), anchor.Offset());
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

// Stands the character up with the game's own animation, and puts them back down after.
void Stand(RE::PlayerCharacter& player, bool up) {
    if (up == stood) return;
    stood = up;
    player.SetSneaking(!up);
    spdlog::info("Cover: {} (crouched now: {})", up ? "standing to look over" : "back down", player.IsSneaking());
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

void CoverStep(RE::PlayerCharacter& player, float delta, bool menu, bool held) {
    if (menu) return;
    const double dt = std::clamp<double>(delta, 0.0, 0.1);
    auto* camera = RE::PlayerCamera::GetSingleton();
    const auto* view = RE::Main::WorldRootCamera();
    const bool able = wanted && camera && view && camera->currentState &&
        camera->currentState->id.get() == RE::CameraStates::k3rdPerson && player.lifeState == 0 &&
        player.knockState == 0 && !player.inSyncAnim &&
        player.interactingState == static_cast<RE::INTERACTING_STATE>(0) && !player.IsSwimming() &&
        !RE::PowerArmor::ActorInPowerArmor(player);
    if (!able) {
        anchored = false;
        anchor.Reset();
        Stand(player, false);
        RestoreBody(player.Get3D());
        return;
    }
    const double x = view->worldToCam[0][0], y = view->worldToCam[0][1];
    if (std::hypot(x, y) > 1e-5) facing = std::atan2(-y, x);

    const auto pad = Scintilla::Live::ReadPadAim();
    if (held != anchored) spdlog::info("Cover: lean mode {}", held ? "on" : "off");
    anchored = held;
    anchor.Step(held, pad.lx, pad.ly, player.IsSneaking(), dt);
    Stand(player, anchor.Up());
    NoteShot(player, facing, pad.attack || (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
}

bool Anchored() { return anchored; }
bool LeanEnabled() { return wanted; }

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
    const double amount = anchor.Amount();
    if (amount == 0) {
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
    const double tilt = convention < 0 ? 0.0 : amount * kTilt;
    const double height = player->IsSneaking() ? 70.0 : 105.0;
    // The tilt carries the gun part of the way; the move makes up the rest.
    const double across = anchor.Side() * std::fmax(0.0, std::abs(anchor.Offset()) - std::abs(std::sin(tilt)) * height);
    const Vec by = Right(facing) * across;
    ourAt = {static_cast<float>(gameAt.x + by.x), static_cast<float>(gameAt.y + by.y), gameAt.z};
    Mat stored{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) stored[i][j] = gameTurn.entry[i][j];
    const Mat turned = Turned(stored, AboutAxis(Forward(facing), tilt), convention == 1);
    model->local.translate = ourAt;
    model->local.rotate = gameTurn;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) model->local.rotate.entry[i][j] = static_cast<float>(turned[i][j]);
    ourTurn = model->local.rotate;
    moved = model;
    RE::NiUpdateData update;
    model->Update(update);
}

CoverLean CurrentLean() { return {anchor.Side(), anchor.View(), anchor.Offset()}; }

void ResetCover() {
    anchor.Reset();
    anchored = fired = stood = checked = false;
    moved = nullptr;
    shots = 0;
}
}
