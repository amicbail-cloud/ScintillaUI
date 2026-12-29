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

// Rising is shown by holding the head at the height asked for, whichever animation is playing, so the stance can
// change part way without a jump.
double crouchHead = 0, standHead = 0;  // head over the character's feet, as last seen in each stance
double settled = 0;                    // seconds since the stance last changed
double lift = 0;                       // how far the drawn character and the camera are moved up

// Leaning aims as well: the game is told the left trigger is held, through its own read of the controller.
std::atomic<bool> holdAim{false};
struct GamePad { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };
using PadFn = DWORD(WINAPI*)(DWORD, GamePad*);
PadFn padOriginal = nullptr, padExOriginal = nullptr;

DWORD Answer(PadFn read, DWORD index, GamePad* state) {
    const DWORD result = read(index, state);
    if (result == 0 && state && holdAim.load()) {
        state->lt = 255;
        state->packet += 0x40000000;  // a changed state has a changed number
    }
    return result;
}
DWORD WINAPI PadRead(DWORD index, GamePad* state) { return Answer(padOriginal, index, state); }
DWORD WINAPI PadReadEx(DWORD index, GamePad* state) { return Answer(padExOriginal, index, state); }

// Points the game's own imports of the controller read at ours. They may be by name or by number.
void HookPad() {
    static bool tried = false;
    if (tried) return;
    tried = true;
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    const auto& imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    int hooked = 0;
    for (auto* dll = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + imports.VirtualAddress);
         imports.Size && dll->Name; ++dll) {
        if (_strnicmp(reinterpret_cast<const char*>(base + dll->Name), "xinput", 6) != 0 || !dll->OriginalFirstThunk)
            continue;
        const auto* names = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + dll->OriginalFirstThunk);
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA*>(base + dll->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots) {
            bool plain = false, extended = false;
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) {
                plain = IMAGE_ORDINAL(names->u1.Ordinal) == 2;
                extended = IMAGE_ORDINAL(names->u1.Ordinal) == 100;
            } else {
                const auto* by = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
                plain = std::strcmp(by->Name, "XInputGetState") == 0;
            }
            if (!plain && !extended) continue;
            DWORD protection = 0;
            if (!VirtualProtect(slots, sizeof(*slots), PAGE_READWRITE, &protection)) continue;
            (plain ? padOriginal : padExOriginal) = reinterpret_cast<PadFn>(slots->u1.Function);
            slots->u1.Function = reinterpret_cast<std::uintptr_t>(plain ? &PadRead : &PadReadEx);
            VirtualProtect(slots, sizeof(*slots), protection, &protection);
            ++hooked;
        }
    }
    if (hooked) spdlog::info("Cover: lean aims ({} controller read hooked)", hooked);
    else spdlog::warn("Cover: the game's controller read was not found, lean will not aim by itself");
}

void HoldAim(bool on) {
    holdAim = on;
    Scintilla::Live::SetAimHeld(on);
}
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
    settled = 0;
    player.SetSneaking(!up);
    // Setting it changes the state; the animation has to be told to move.
    static const RE::BSFixedString rise{"sneakStop"}, duck{"sneakStart"};
    const bool played = player.NotifyAnimationGraphImpl(up ? rise : duck);
    spdlog::info("Cover: {} (crouched now: {}, animation {})", up ? "standing to look over" : "back down",
        player.IsSneaking(), played ? "taken" : "refused");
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
    HookPad();
    if (menu) { HoldAim(false); return; }
    const double dt = std::clamp<double>(delta, 0.0, 0.1);
    auto* camera = RE::PlayerCamera::GetSingleton();
    const auto* view = RE::Main::WorldRootCamera();
    const bool able = wanted && camera && view && camera->currentState &&
        camera->currentState->id.get() == RE::CameraStates::k3rdPerson && player.lifeState == 0 &&
        player.knockState == 0 && !player.inSyncAnim &&
        player.interactingState == static_cast<RE::INTERACTING_STATE>(0) && !player.IsSwimming() &&
        !RE::PowerArmor::ActorInPowerArmor(player);
    if (!able) {
        HoldAim(false);
        anchored = false;
        anchor.Reset();
        lift = 0;
        Stand(player, false);
        RestoreBody(player.Get3D());
        return;
    }
    const double x = view->worldToCam[0][0], y = view->worldToCam[0][1];
    if (std::hypot(x, y) > 1e-5) facing = std::atan2(-y, x);

    // Only with a weapon out, as leaning without aiming looks wrong.
    held = held && player.GetWeaponMagicDrawn();
    HoldAim(held);
    const auto pad = Scintilla::Live::ReadPadAim();
    if (held != anchored) spdlog::info("Cover: lean mode {}", held ? "on" : "off");
    anchored = held;
    anchor.Step(held, pad.lx, pad.ly, player.IsSneaking(), dt);
    Stand(player, anchor.Up());
    settled += dt;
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
    const double rise = anchor.Rise();
    lift = 0;
    static const RE::BSFixedString headName{"HEAD"};
    if (const auto* head = model->GetObjectByName(headName)) {
        const double height = head->world.translate.z - model->world.translate.z;
        if (height > 20 && height < 200) {
            if (settled > 0.6 && rise == 0) (player->IsSneaking() ? crouchHead : standHead) = height;
            if (settled > 0.6 && anchor.Up() && rise > 0.95) standHead = height;
            const bool rising = rise > 0 || (settled < 0.6 && crouchHead > 0 && player->IsSneaking());
            if (rising && crouchHead > 0) {
                const double full = standHead > crouchHead + 10 ? standHead - crouchHead : kUsualRise;
                lift = std::clamp(crouchHead + rise * full - height, -60.0, 60.0);
            }
        }
    }
    if (amount == 0 && lift == 0) {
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
    ourAt = {static_cast<float>(gameAt.x + by.x), static_cast<float>(gameAt.y + by.y), static_cast<float>(gameAt.z + lift)};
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

CoverLean CurrentLean() { return {anchor.Side(), anchor.View(), anchor.Offset(), lift}; }

void ResetCover() {
    HoldAim(false);
    anchor.Reset();
    anchored = fired = stood = checked = false;
    crouchHead = standHead = lift = settled = 0;
    moved = nullptr;
    shots = 0;
}
}
