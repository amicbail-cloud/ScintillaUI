#include "PluginState.h"
#include "TakeCover.h"
#include "CoverCore.h"
#include "CoverTest.h"
#include "LockOn.h"
#include "Movement.h"
#include "Pose.h"
#include "PoseCore.h"

namespace Scintilla::Plugin {
namespace {
using namespace Scintilla::Cover;
using Scintilla::Pose::Approach;

enum class At { Out, Cover, Over, Round };
At at = At::Out;
Wall wall;
int side = 1;
bool wasSneaking = false, coverSneaking = false;
double entryX = 0, entryY = 0, inFor = 0;
double torso = 0;                          // how far their chest is turned from their heading in this animation
double shiftX = 0, shiftY = 0, tilt = 0;   // how far the drawn character is moved from where the game has them
double stepOut = 0;
bool stickReady = false, aimWas = false, fireWas = false, noCornerSaid = false, told = false;

// Things to do a moment apart: the animation graph ignores what arrives while it is still changing.
struct Later { double after; int sneak; const char* event; };
std::vector<Later> later;

void Stance(RE::PlayerCharacter& player, bool sneak) {
    static const RE::BSFixedString rise{"sneakStop"}, duck{"sneakStart"};
    player.SetSneaking(sneak);
    player.NotifyAnimationGraphImpl(sneak ? duck : rise);
}

void Send(RE::PlayerCharacter& player, const char* event) {
    const RE::BSFixedString name{event};
    const bool taken = player.NotifyAnimationGraphImpl(name);
    static int said = 0;
    if (said < 200) {
        ++said;
        spdlog::info("Cover: {} {} (crouched {})", event, taken ? "accepted" : "refused", player.IsSneaking());
    }
}

void Run(RE::PlayerCharacter& player, const Later& step) {
    if (step.sneak >= 0 && player.IsSneaking() != (step.sneak != 0)) Stance(player, step.sneak != 0);
    if (step.event) Send(player, step.event);
}

void Tick(RE::PlayerCharacter& player, double dt) {
    if (later.empty()) return;
    later.front().after -= dt;
    if (later.front().after > 0) return;
    const Later step = later.front();
    later.erase(later.begin());
    Run(player, step);
}

const char* EnterEvent() {
    if (wall.tall) return side > 0 ? "enterCoverStandingRight" : "enterCoverStandingLeft";
    return side > 0 ? "enterCoverRight" : "enterCoverLeft";
}

void Settle() { later = {{0.0, coverSneaking ? 1 : 0, nullptr}, {0.15, -1, EnterEvent()}}; }

auto Rays(RE::PlayerCharacter& player) {
    return [&player](double x, double y, double z, double dx, double dy, double reach) {
        const RE::NiPoint3 from{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)};
        const RE::NiPoint3 to{static_cast<float>(x + dx * reach), static_cast<float>(y + dy * reach), from.z};
        return WallDistance(player, from, to);
    };
}

// The way the camera looks, as a heading.
std::optional<double> Looking() {
    const auto* view = RE::Main::WorldRootCamera();
    if (!view) return std::nullopt;
    const double x = view->worldToCam[0][0], y = view->worldToCam[0][1];
    if (std::hypot(x, y) < 1e-5) return std::nullopt;
    return std::atan2(-y, x);
}

void Enter(RE::PlayerCharacter& player) {
    if (!MovementOn()) { CoverSay("Cover needs free movement switched on"); return; }
    const auto moving = player.DoGetCharacterState();
    if (moving == RE::IMovementState::CHARACTER_STATE::kJumping || moving == RE::IMovementState::CHARACTER_STATE::kInAir)
        return;
    const auto& place = player.data.location;
    const auto ray = Rays(player);
    const auto found = FindWall(place.x, place.y, place.z, ray);
    if (!found) { CoverSay("Nothing close enough to take cover against"); return; }
    wall = *found;
    const bool right = wall.tall && FindCorner(place.x, place.y, place.z, wall, 1, ray).has_value();
    const bool left = wall.tall && FindCorner(place.x, place.y, place.z, wall, -1, ray).has_value();
    // Face the open end. With none, or two, face the way the camera is turned.
    const double heading = Looking().value_or(player.data.angle.z);
    if (right != left) side = right ? 1 : -1;
    else side = std::sin(heading) * wall.RightX() + std::cos(heading) * wall.RightY() >= 0 ? 1 : -1;
    wasSneaking = player.IsSneaking();
    coverSneaking = !wall.tall;
    entryX = place.x;
    entryY = place.y;
    inFor = torso = shiftX = shiftY = tilt = 0;
    stickReady = noCornerSaid = told = false;
    aimWas = fireWas = true;  // a button already down does not count
    at = At::Cover;
    Settle();
    spdlog::info("Cover: wall out {:.2f} {:.2f}, {:.0f} away, {}, corners right {} left {}", wall.nx, wall.ny,
        wall.Away(place.x, place.y), wall.tall ? "tall" : "low", right, left);
    CoverSay(std::format("In cover ({}), facing {}", wall.tall ? "tall" : "low", side > 0 ? "right" : "left"));
}

void Leave(RE::PlayerCharacter& player, const char* why, bool restore) {
    if (at == At::Out) return;
    at = At::Out;
    spdlog::info("Cover: leaving, {}", why);
    // The stance goes back to what it was, and the graph is told either way so the camera follows.
    const bool sneak = restore ? wasSneaking : player.IsSneaking();
    later = {{0.0, -1, "ExitCover"}, {0.2, sneak ? 1 : 0, nullptr}, {0.1, -1, sneak ? "sneakStart" : "sneakStop"}};
    CoverSay("Out of cover");
}

// Out from cover to shoot: stand up over a low top, or step round a corner.
bool Peek(RE::PlayerCharacter& player) {
    const auto& place = player.data.location;
    if (wall.tall) {
        const auto edge = FindCorner(place.x, place.y, place.z, wall, side, Rays(player));
        if (!edge) return false;
        stepOut = StepOut(*edge);
        at = At::Round;
    } else
        at = At::Over;
    later.clear();
    Send(player, "ExitCover");
    if (at == At::Over) Stance(player, false);
    // Turn the view past the wall unless it already looks that way.
    const double past = std::atan2(-wall.nx, -wall.ny);
    if (const auto heading = Looking(); !heading || std::cos(*heading - past) < 0.25) PointView(past);
    CoverSay(at == At::Over ? "Up over the top" : "Leaning round the corner");
    return true;
}

// Where the drawn character should be moved to, and ease it there.
void Move(RE::PlayerCharacter& player, double dt) {
    double wantX = 0, wantY = 0, wantTilt = 0;
    const auto& place = player.data.location;
    const double away = at == At::Out ? 0.0 : wall.Away(place.x, place.y);
    if (at == At::Cover) {
        // The game stops them short of the wall, so the drawn body is taken the rest of the way.
        double gap = away - 16.0;
        if (const auto chest = PlayerTorso()) {
            torso += std::remainder(chest->yaw - torso, 2.0 * std::numbers::pi) * (1.0 - std::exp(-8.0 * dt));
            const double h = player.data.angle.z;
            const double rx = chest->ahead * std::sin(h) + chest->across * std::cos(h);
            const double ry = chest->ahead * std::cos(h) - chest->across * std::sin(h);
            gap = away + rx * wall.nx + ry * wall.ny - 13.0;
            if (!told && inFor > 0.8) {
                told = true;
                spdlog::info("Cover: chest turned {:.2f} from heading, {:.0f} ahead, {:.0f} across, gap {:.0f}", chest->yaw,
                    chest->ahead, chest->across, gap);
            }
        }
        gap = std::clamp(gap, -25.0, 60.0);
        wantX = -wall.nx * gap;
        wantY = -wall.ny * gap;
    } else if (at == At::Over) {
        const double gap = std::clamp(away - 24.0, 0.0, 40.0);
        wantX = -wall.nx * gap;
        wantY = -wall.ny * gap;
    } else if (at == At::Round) {
        const double ox = wall.RightX() * side, oy = wall.RightY() * side, h = player.data.angle.z;
        wantX = ox * stepOut;
        wantY = oy * stepOut;
        wantTilt = kTilt * (ox * std::cos(h) - oy * std::sin(h));
    }
    if (at == At::Cover) {
        const double turn = std::remainder(CoverYaw() - player.data.angle.z, 2.0 * std::numbers::pi);
        player.data.angle.z = static_cast<float>(player.data.angle.z + std::clamp(turn, -10.0 * dt, 10.0 * dt));
    }
    shiftX = Approach(shiftX, wantX, 10.0, dt);
    shiftY = Approach(shiftY, wantY, 10.0, dt);
    tilt = Approach(tilt, wantTilt, 10.0, dt);
}
}

void TakeCoverTap(RE::PlayerCharacter& player) {
    if (at == At::Out) Enter(player);
    else Leave(player, "tapped again", true);
}

void TakeCoverStep(RE::PlayerCharacter& player, double dt, const CoverInput& input) {
    Tick(player, dt);
    const bool aimed = input.aim && !aimWas, fired = input.fire && !fireWas;
    aimWas = input.aim;
    fireWas = input.fire;
    Move(player, dt);
    if (at == At::Out) return;
    inFor += dt;
    const auto& place = player.data.location;
    if (!CoverTestOn()) { Leave(player, "switched off", true); return; }
    if (std::hypot(place.x - entryX, place.y - entryY) > 60.0) { Leave(player, "moved away", true); return; }

    if (at == At::Cover) {
        if (later.empty() && player.IsSneaking() != coverSneaking) { Leave(player, "crouch pressed", false); return; }
        if (!input.holding && (aimed || fired)) { Leave(player, aimed ? "aimed" : "fired", true); return; }
        const double push = std::hypot(input.x, input.y);
        if (push < 0.35) stickReady = true;
        else if (stickReady && push > 0.6 && !input.holding) {
            const double way = Looking().value_or(player.data.angle.z) + std::atan2(input.x, input.y);
            const Push meant = Meaning(wall, std::sin(way), std::cos(way));
            if (meant == Push::Leave) { Leave(player, "pushed away from the wall", true); return; }
            if (meant != Push::None) {
                stickReady = false;
                const int to = meant == Push::Right ? 1 : -1;
                if (to != side) {
                    side = to;
                    told = false;
                    inFor = 0;
                    later = {{0.0, -1, "ExitCover"}, {0.15, -1, EnterEvent()}};
                    CoverSay(side > 0 ? "Facing right" : "Facing left");
                }
            }
        }
        if (!input.holding) noCornerSaid = false;
        else if (!Peek(player) && !noCornerSaid) {
            noCornerSaid = true;
            CoverSay(side > 0 ? "No corner on your right" : "No corner on your left");
        }
    } else if (!input.holding) {
        at = At::Cover;
        stickReady = false;
        Settle();
    }
}

void DropCover(RE::PlayerCharacter& player, const char* why) {
    if (at == At::Out && later.empty()) return;
    if (at != At::Out) {
        spdlog::info("Cover: dropped, {}", why);
        later = {{0.0, -1, "ExitCover"}, {0.0, wasSneaking ? 1 : 0, nullptr}, {0.0, -1, wasSneaking ? "sneakStart" : "sneakStop"}};
        at = At::Out;
    }
    for (const auto& step : later) Run(player, step);
    later.clear();
    shiftX = shiftY = tilt = 0;
}

bool InCover() { return at != At::Out; }
bool CoverPinned() { return at == At::Cover; }
bool CoverPeeking() { return at == At::Over || at == At::Round; }
double CoverYaw() { return std::atan2(wall.nx, wall.ny) - torso; }
int CoverSide() { return side; }

std::optional<CoverShift> CoverBody() {
    if (std::hypot(shiftX, shiftY) < 0.5 && std::abs(tilt) < 0.002) return std::nullopt;
    return CoverShift{shiftX, shiftY, tilt};
}

std::optional<CoverView> CoverCamera() {
    if (at != At::Round || stepOut <= 0) return std::nullopt;
    const auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return std::nullopt;
    const double h = player->data.angle.z;
    const double across = shiftX * std::cos(h) - shiftY * std::sin(h);
    return CoverView{across < 0 ? -1 : 1, std::clamp(std::abs(across) / stepOut, 0.0, 1.0), across};
}

void ResetTakeCover() {
    at = At::Out;
    later.clear();
    shiftX = shiftY = tilt = torso = 0;
}
}
