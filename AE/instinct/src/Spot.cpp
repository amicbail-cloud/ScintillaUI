// Marks the cover found round the player: a line on the corner or along the top of something low, and in cover an arrow
// for the way they will come out. The test drawing, of everything found and a figure-sized box on the one being looked at,
// is still here behind its own switches. Looking is spread over several frames; drawing is done every frame.
#include "PluginState.h"
#include "Grab.h"
#include "EnemyCard.h"
#include "SpotCore.h"
#include "Spot.h"
#include "TakeCover.h"
#include "Body.h"
#include "LockOn.h"
#include "Select.h"
#include "Damage.h"
#include "Live.h"

namespace Scintilla::Plugin {
namespace {
using namespace Scintilla::Spot;

constexpr int kRaysAFrame = 4;
constexpr double kAimReach = 150.0;  // a line further than this from the place looked at gets no box
constexpr double kMarkReach = 220.0;  // cover further from them than this is not marked
constexpr double kMarkRun = 90.0, kMarkHalf = 75.0;  // how much line: back from a corner, and either side on something low

bool showEdges = false, showStand = false, showLow = false, showCrouch = false, showBody = false, showMarks = false;
Sweep sweep;
bool sweeping = false, up = false;
std::vector<Edge> edges;
std::vector<Low> lows;
std::string sent;

bool Wanted() { return showMarks || showEdges || showStand || showLow || showCrouch || showBody; }

RE::NiPoint3 ToGame(Vec v) { return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}; }

void Put(const std::string& text) {
    if (text == sent && text == "null") return;
    if (!domReady || !ViewValid()) return;
    const bool gone = text == "null";
    if (!gone) api->Show(g_view);
    if (text != sent) api->InteropCall(g_view, "hudSpots", text.c_str());
    sent = text;
    up = !gone;
    if (!InspectShowing() && gone && !MarkerShowing() && !DamageShowing() && !CirclesShowing() && !EnemyCardShowing()) api->Hide(g_view);
}

// From the world to shares of the screen. A line is cut where it passes behind the camera.
struct Camera {
    const RE::NiCamera* view;
    std::array<double, 3> Clip(Vec p) const {
        const auto row = [&](int i) {
            const auto& m = view->worldToCam;
            return m[i][0] * p.x + m[i][1] * p.y + m[i][2] * p.z + m[i][3];
        };
        return {row(0), row(1), row(3)};
    }
    static std::pair<double, double> Screen(const std::array<double, 3>& c) {
        return {(c[0] / c[2] + 1.0) / 2.0, (1.0 - c[1] / c[2]) / 2.0};
    }
    static bool Near(double x, double y) { return x > -1.0 && x < 2.0 && y > -1.0 && y < 2.0; }
    bool Line(Vec from, Vec to, std::string& out) const {
        auto a = Clip(from), b = Clip(to);
        constexpr double kFront = 5.0;
        if (a[2] < kFront && b[2] < kFront) return false;
        const auto pull = [](std::array<double, 3>& behind, const std::array<double, 3>& ahead) {
            const double t = (kFront - behind[2]) / (ahead[2] - behind[2]);
            for (int i = 0; i < 3; ++i) behind[i] += (ahead[i] - behind[i]) * t;
        };
        if (a[2] < kFront) pull(a, b);
        if (b[2] < kFront) pull(b, a);
        const auto [x1, y1] = Screen(a);
        const auto [x2, y2] = Screen(b);
        if (!Near(x1, y1) && !Near(x2, y2)) return false;
        out += std::format("{}[{:.4f},{:.4f},{:.4f},{:.4f}]", out.empty() ? "" : ",", x1, y1, x2, y2);
        return true;
    }
    std::string Corners(const std::array<Vec, 8>& box) const {
        std::string out;
        for (const auto& corner : box) {
            const auto c = Clip(corner);
            if (c[2] < 5.0) return "null";
            const auto [x, y] = Screen(c);
            out += std::format("{}{:.4f},{:.4f}", out.empty() ? "[" : ",", x, y);
        }
        return out + "]";
    }
};

// What the middle of the screen is on.
Vec LookedAt(RE::PlayerCharacter& player, const RE::NiCamera& view) {
    const auto& at = view.world.translate;
    const Vec eye{at.x, at.y, at.z};
    const auto& m = view.worldToCam;
    const Vec ahead = Unit(Vec{m[3][0], m[3][1], m[3][2]}, {0, 1, 0});
    const auto hit = SurfaceBeside(player, ToGame(eye), ToGame(eye + ahead * 2000.0));
    return eye + ahead * hit.value_or(400.0);
}

// How far along a line, as a share of it, the place nearest `aim` lies, and how far off that is, seen from above.
std::pair<double, double> Nearest(Vec from, Vec to, Vec aim) {
    const double x = to.x - from.x, y = to.y - from.y;
    const double t = std::clamp(((aim.x - from.x) * x + (aim.y - from.y) * y) / std::max(1.0, x * x + y * y), 0.0, 1.0);
    return {t, std::hypot(aim.x - from.x - x * t, aim.y - from.y - y * t)};
}

// The shapes the arms are kept out of, and the points of what is carried, in white.
void DrawBody(const Camera& camera, std::string& white) {
    BodyShapes body;
    std::vector<Vec> carried;
    if (!ShownShapes(body, carried)) return;
    constexpr int kRound = 8;
    for (const auto& part : body) {
        const auto ring = [&](Vec centre, int i) {
            const double a = i * 2.0 * std::numbers::pi / kRound, across = std::cos(a), deep = std::sin(a);
            return centre + part.right * (across * part.size.side) +
                part.front * (deep * (deep >= 0 ? part.size.front : part.size.back));
        };
        for (int i = 0; i < kRound; ++i) {
            camera.Line(ring(part.a, i), ring(part.a, i + 1), white);
            camera.Line(ring(part.b, i), ring(part.b, i + 1), white);
            if (i % 2 == 0) camera.Line(ring(part.a, i), ring(part.b, i), white);
        }
    }
    for (const auto& p : carried) {
        camera.Line(p - Vec{0.8, 0, 0}, p + Vec{0.8, 0, 0}, white);
        camera.Line(p - Vec{0, 0, 0.8}, p + Vec{0, 0, 0.8}, white);
    }
}

// The one piece of cover to mark: near them, and the more so for being what they look at.
void MarkCover(const Camera& camera, Vec feet, Vec aim, std::string& marks) {
    const Edge* edge = nullptr;
    const Low* low = nullptr;
    double best = 1e9, share = 0;
    const auto weigh = [&](Vec from, Vec to) -> std::optional<double> {
        const double off = Nearest(from, to, feet).second;
        if (off > kMarkReach || std::abs(from.z - feet.z) > 60.0) return std::nullopt;
        return off + 0.3 * std::min(Nearest(from, to, aim).second, kMarkReach);
    };
    for (const auto& e : edges)
        if (const auto worth = weigh(e.foot - e.along * e.run, e.foot); worth && *worth < best)
            best = *worth, edge = &e, low = nullptr;
    for (const auto& l : lows)
        if (const auto worth = weigh(l.from, l.to); worth && *worth < best)
            best = *worth, low = &l, edge = nullptr, share = Nearest(l.from, l.to, aim).first;
    if (edge) {
        // Along the foot of the wall to the corner, and upright on the corner itself.
        const Vec off = edge->out * 1.5, end = edge->foot + off;
        camera.Line(end - edge->along * std::min(edge->run, kMarkRun) + Vec{0, 0, 2}, end + Vec{0, 0, 2}, marks);
        camera.Line(end + Vec{0, 0, 65}, end + Vec{0, 0, 100}, marks);
    }
    if (low) {
        const double length = Length(low->to - low->from);
        if (length < 1.0) return;
        const double from = std::max(0.0, share - kMarkHalf / length), to = std::min(1.0, share + kMarkHalf / length);
        const Vec top = low->out * 1.5 + Vec{0, 0, low->top + 1.0};
        const Vec run = low->to - low->from;  // not Along(): that keeps a figure's width clear of the ends
        camera.Line(low->from + run * from + top, low->from + run * to + top, marks);
    }
}

// The arrow of the way out: its place on screen, and 0 for left, 1 for right, 2 for up.
std::string Arrow(const Camera& camera, const CoverArrow& arrow) {
    const Vec at{arrow.x, arrow.y, arrow.z};
    const auto here = camera.Clip(at);
    if (here[2] < 5.0) return "null";
    const auto [x, y] = Camera::Screen(here);
    int way = 2;
    if (!arrow.over) {
        const auto there = camera.Clip(at + Vec{arrow.dx, arrow.dy, 0} * 20.0);
        if (there[2] < 5.0) return "null";
        way = Camera::Screen(there).first >= x ? 1 : 0;
    }
    return std::format("[{:.4f},{:.4f},{}]", x, y, way);
}

void DrawArrow(RE::PlayerCharacter& player) {
    const auto* view = RE::Main::WorldRootCamera();
    const auto arrow = ArrowShown(player);
    if (!view || !arrow) { Put("null"); return; }
    const auto text = Arrow(Camera{view}, *arrow);
    Put(text == "null" ? text : std::format("{{\"a\":{}}}", text));
}

void Draw(RE::PlayerCharacter& player) {
    const auto* view = RE::Main::WorldRootCamera();
    if (!view) { Put("null"); return; }
    const Camera camera{view};
    const Vec aim = LookedAt(player, *view), raise{0, 0, 2};
    std::string green, blue, stand = "null", crouch = "null";

    const Edge* bestEdge = nullptr;
    double edgeOff = kAimReach, edgeShare = 0;
    for (const auto& e : edges) {
        const Vec back = e.foot - e.along * e.run;
        if (showEdges) {
            camera.Line(back + raise, e.foot + raise, green);
            if (e.reveal > 0) camera.Line(e.foot + raise, e.foot - e.out * e.reveal + raise, green);
        }
        const auto [share, off] = Nearest(back, e.foot, aim);
        if (off < edgeOff) bestEdge = &e, edgeOff = off, edgeShare = share;
    }
    if (showStand && bestEdge) {
        const auto& e = *bestEdge;
        const Vec middle = Along(e.foot - e.along * e.run, e.foot, edgeShare);
        stand = camera.Corners(Box(middle, e.along, e.out, kBodyDeep, kBodyTall));
    }

    const Low* bestLow = nullptr;
    double lowOff = kAimReach, lowShare = 0;
    for (const auto& l : lows) {
        if (showLow) camera.Line(l.from + l.out + raise, l.to + l.out + raise, blue);
        const auto [share, off] = Nearest(l.from, l.to, aim);
        if (off < lowOff) bestLow = &l, lowOff = off, lowShare = share;
    }
    if (showCrouch && bestLow) {
        const auto& l = *bestLow;
        crouch = camera.Corners(Box(Along(l.from, l.to, lowShare), Unit(l.to - l.from), l.out, kCrouchDeep, kCrouchTall));
    }

    std::string white, marks;
    if (showBody) DrawBody(camera, white);
    const auto& at = player.data.location;
    if (showMarks) MarkCover(camera, {at.x, at.y, at.z}, aim, marks);

    if (green.empty() && blue.empty() && white.empty() && marks.empty() && stand == "null" && crouch == "null") {
        Put("null");
        return;
    }
    Put(std::format("{{\"g\":[{}],\"b\":[{}],\"w\":[{}],\"m\":[{}],\"s\":{},\"c\":{}}}", green, blue, white, marks,
        stand, crouch));
}

void Look(RE::PlayerCharacter& player) {
    const auto& at = player.data.location;
    const Vec feet{at.x, at.y, at.z};
    if (!sweeping) {
        sweep.Begin(feet);
        sweeping = true;
    }
    const Cast cast = [&](Vec from, Vec to) { return SurfaceBeside(player, ToGame(from), ToGame(to)); };
    sweep.Step(cast, kRaysAFrame);
    if (!sweep.Done()) return;
    sweeping = false;
    static std::size_t told = 0, lastEdges = 0, lastLows = 0;
    if (told < 60 && (sweep.edges.size() != lastEdges || sweep.lows.size() != lastLows)) {
        ++told;
        lastEdges = sweep.edges.size();
        lastLows = sweep.lows.size();
        spdlog::info("Spots: {} edges and {} low places round {:.0f} {:.0f} {:.0f}", lastEdges, lastLows, feet.x, feet.y, feet.z);
        for (const auto& e : sweep.edges)
            spdlog::info("Spots:   edge at {:.0f} {:.0f} {:.0f}, wall run {:.0f}, round the corner {:.0f}", e.foot.x, e.foot.y,
                e.foot.z, e.run, e.reveal);
        for (const auto& l : sweep.lows)
            spdlog::info("Spots:   low at {:.0f} {:.0f} {:.0f}, {:.0f} long, {:.0f} high", l.from.x, l.from.y, l.from.z,
                Length(l.to - l.from), l.top);
    }
    edges = std::move(sweep.edges);
    lows = std::move(sweep.lows);
}
}

void ConfigureSpots(const Scintilla::Ini& defaults, const Scintilla::Ini& changes) {
    const auto choice = [&](const char* key, int fallback) {
        for (const auto* ini : {&defaults, &changes})
            if (const auto it = ini->find(key); it != ini->end()) fallback = it->second;
        return fallback;
    };
    const bool on = choice("bSectionSpots", 1) != 0;
    showMarks = choice("bCoverMarks", 1) != 0;
    showEdges = on && choice("bSpotEdges", 0) != 0;
    showStand = on && choice("bSpotStand", 0) != 0;
    showLow = on && choice("bSpotLow", 0) != 0;
    showCrouch = on && choice("bSpotCrouch", 0) != 0;
    showBody = on && choice("bSpotBody", 0) != 0;
    if (!Wanted()) ResetSpots();
}

void SpotStep(RE::PlayerCharacter& player, bool menu) {
    if (!session || menu || !Wanted() || !player.GetParentCell() || Scintilla::Live::LatestNativeHud().hidden) {
        ClearSpots();
        return;
    }
    // In cover they are there already: only the arrow.
    if (InCover()) {
        if (showMarks) DrawArrow(player);
        else ClearSpots();
        return;
    }
    Look(player);
    Draw(player);
}

void ClearSpots() {
    if (up) Put("null");
}

void ResetSpots() {
    ClearSpots();
    sweeping = false;
    edges.clear();
    lows.clear();
}

bool SpotsShowing() { return up; }
}
