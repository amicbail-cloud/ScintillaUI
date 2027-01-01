#include "PluginState.h"
#include "FloatName.h"
#include "SelectCore.h"
#include "../../src/DamageCore.h"

// Without ScintillaUI the prompt in the middle of the screen is the game's own (the HUD menu's RolloverWidget). Rather
// than draw a second one, that widget is moved to the item and put back afterwards.
namespace Scintilla::Plugin {
namespace {
using GValue = RE::Scaleform::GFx::Value;
constexpr const char* kWidget = "root.CenterGroup_mc.RolloverWidget_mc";
constexpr const char* kGroup = "root.CenterGroup_mc";

std::atomic<bool> moved{false};  // the widget is away from where the game put it

double Number(const GValue& object, const char* name, double fallback) {
    GValue member;
    if (!object.IsObject() || !object.GetMember(name, &member)) return fallback;
    if (member.IsNumber()) return member.GetNumber();
    if (member.IsInt()) return member.GetInt();
    if (member.IsUInt()) return member.GetUInt();
    return fallback;
}

// On the UI thread only.
void Apply(const std::optional<std::array<double, 2>>& at) {
    static std::uintptr_t movieSeen = 0;
    static double homeX = 0, homeY = 0, restX = 0, restY = 0;  // the game's place, and where the widget was left
    static bool away = false;
    static int logged = 0;

    auto* ui = RE::UI::GetSingleton();
    if (!ui) return;
    auto menu = ui->GetMenu(RE::BSFixedString("HUDMenu"));
    if (!menu || !menu->uiMovie) return;
    auto movie = menu->uiMovie;
    if (const auto identity = reinterpret_cast<std::uintptr_t>(movie.get()); identity != movieSeen) {
        movieSeen = identity;
        away = false;
        moved = false;
    }
    GValue widget, group;
    if (!movie->GetVariable(&widget, kWidget) || !widget.IsObject() || !movie->GetVariable(&group, kGroup) ||
        !group.IsObject()) {
        if (logged < 3) {
            ++logged;
            spdlog::info("Name: this HUD has no rollover widget to move");
        }
        return;
    }
    const auto put = [&](double x, double y) {
        widget.SetMember("x", GValue(x));
        widget.SetMember("y", GValue(y));
    };
    const auto back = [&] {
        if (away) put(homeX, homeY);
        away = false;
        moved = false;
    };
    if (!at) { back(); return; }

    // The part of the stage the screen shows. Wider or taller screens than 16:9 show more than the authored 1280 by 720.
    const auto rect = movie->GetVisibleFrameRect();
    double left = rect.x1, top = rect.y1, width = rect.x2 - rect.x1, height = rect.y2 - rect.y1;
    if (width > 8000) { left /= 20; top /= 20; width /= 20; height /= 20; }  // given in twips
    if (!(width > 500 && width < 5000 && height > 300 && height < 3000)) { left = 0; top = 0; width = 1280; height = 720; }

    const double groupX = Number(group, "x", 640), groupY = Number(group, "y", 360);
    const double scaleX = Number(group, "scaleX", 1), scaleY = Number(group, "scaleY", 1);
    if (std::abs(scaleX) < 0.05 || std::abs(scaleY) < 0.05) { back(); return; }

    const double x = Number(widget, "x", 0), y = Number(widget, "y", 0);
    // If it is not where it was left, the game has placed it again: that is its new home.
    if (!away || std::abs(x - restX) > 0.5 || std::abs(y - restY) > 0.5) { homeX = x; homeY = y; }

    // Where the widget's drawing sits around its own origin, so its bottom middle can be put just above the item.
    double middle = 0, bottom = 0;
    GValue bounds;
    const std::array<GValue, 1> space{group};
    if (widget.Invoke("getBounds", &bounds, space) && bounds.IsObject()) {
        const double bx = Number(bounds, "x", x), by = Number(bounds, "y", y);
        const double bw = Number(bounds, "width", 0), bh = Number(bounds, "height", 0);
        if (bw > 1 && bh > 1 && bw < 900 && bh < 600) {
            middle = bx + bw / 2 - x;
            bottom = by + bh - y;
        }
    }
    const double targetX = (left + (*at)[0] * width - groupX) / scaleX;
    const double targetY = (top + (*at)[1] * height - groupY) / scaleY;
    restX = targetX - middle;
    restY = targetY - bottom;
    put(restX, restY);
    if (!away && logged < 6) {
        ++logged;
        spdlog::info("Name: moved over the item (screen {:.2f}, {:.2f}; view {:.0f} by {:.0f}; home {:.0f}, {:.0f})",
            (*at)[0], (*at)[1], width, height, homeX, homeY);
    }
    away = true;
    moved = true;
}

std::atomic<bool> marksFailed{false};

// On the UI thread only. One sheet on the HUD holds every circle and is wiped and drawn again each time, so nothing
// of the game's is held on to between frames: a load makes a new HUD and the sheet is simply made again.
void Draw(const std::vector<HudMark>& marks, double size, const std::vector<HudPoint>& frame) {
    static int logged = 0;
    auto* ui = RE::UI::GetSingleton();
    if (!ui) return;
    auto menu = ui->GetMenu(RE::BSFixedString("HUDMenu"));
    if (!menu || !menu->uiMovie) return;
    auto movie = menu->uiMovie;
    GValue root, sheet, pen;
    if (!movie->GetVariable(&root, "root") || !root.IsObject()) return;
    const std::array<GValue, 1> name{GValue("WastelandInstinctMarks")};
    root.Invoke("getChildByName", &sheet, name);
    if (!sheet.IsObject()) {
        if (marks.empty() && frame.empty()) return;
        movie->CreateObject(&sheet, "flash.display.Sprite");
        const std::array<GValue, 1> child{sheet};
        if (!sheet.IsObject() || !sheet.SetMember("name", name[0]) || !root.Invoke("addChild", nullptr, child)) {
            marksFailed = true;
            spdlog::warn("Circles: the HUD could not be drawn on; using the overlay");
            return;
        }
        spdlog::info("Circles: drawn by the game's HUD");
    }
    if (!sheet.GetMember("graphics", &pen) || !pen.IsObject()) {
        marksFailed = true;
        spdlog::warn("Circles: the HUD gave nothing to draw with; using the overlay");
        return;
    }
    pen.Invoke("clear");
    const auto* camera = RE::Main::WorldRootCamera();
    if ((marks.empty() && frame.empty()) || !camera) return;

    const auto rect = movie->GetVisibleFrameRect();
    double left = rect.x1, top = rect.y1, width = rect.x2 - rect.x1, height = rect.y2 - rect.y1;
    if (width > 8000) { left /= 20; top /= 20; width /= 20; height /= 20; }  // given in twips
    if (!(width > 500 && width < 5000 && height > 300 && height < 3000)) { left = 0; top = 0; width = 1280; height = 720; }
    const double unit = size * width / 1920.0;  // one pixel of a 1920 wide screen

    const auto line = [&](double thick, std::uint32_t colour, double solid) {
        const std::array<GValue, 3> args{GValue(thick), GValue(colour), GValue(solid)};
        pen.Invoke("lineStyle", nullptr, args);
    };
    // The outline goes on first, under any circle.
    std::vector<Scintilla::Select::Point2> corners;
    for (const auto& point : frame) {
        const auto at = Scintilla::Damage::Project(camera->worldToCam, point[0], point[1], point[2]);
        if (!at) { corners.clear(); break; }  // part of it is behind the camera
        corners.emplace_back(left + at->x * width, top + at->y * height);
    }
    const auto outline = Scintilla::Select::Padded(Scintilla::Select::Hull(std::move(corners)), 7.0 * unit / std::max(size, 0.1));
    if (!outline.empty()) {
        double lowX = 1e9, highX = -1e9, lowY = 1e9, highY = -1e9;
        for (const auto& [x, y] : outline) {
            lowX = std::min(lowX, x); highX = std::max(highX, x);
            lowY = std::min(lowY, y); highY = std::max(highY, y);
        }
        // Filling the screen, a frame says nothing and only gets in the way.
        if (highX - lowX < width * 0.6 && highY - lowY < height * 0.75) {
            const double thin = width / 1920.0;
            const auto trace = [&] {
                const auto to = [&](const char* how, const Scintilla::Select::Point2& p) {
                    const std::array<GValue, 2> args{GValue(p.first), GValue(p.second)};
                    pen.Invoke(how, nullptr, args);
                };
                to("moveTo", outline.front());
                for (std::size_t i = 1; i < outline.size(); ++i) to("lineTo", outline[i]);
                to("lineTo", outline.front());
            };
            line(5.0 * thin, 0x000000u, 0.45);
            trace();
            line(2.0 * thin, 0xFFE8A0u, 0.95);
            trace();
        }
    }
    for (const auto& mark : marks) {
        const auto at = Scintilla::Damage::Project(camera->worldToCam, mark.x, mark.y, mark.z);
        if (!at) continue;
        const std::array<GValue, 3> circle{GValue(left + at->x * width), GValue(top + at->y * height), GValue(9.0 * unit)};
        const std::uint32_t colour = mark.reach ? 0xFFE8A0u : 0xFFFFFFu;  // cream once the hand can get to it
        line(4.0 * unit, 0x000000u, 0.55 * mark.solid);  // a dark edge, to read against a bright wall
        pen.Invoke("drawCircle", nullptr, circle);
        if (mark.reach) {  // and a second ring outside it
            const std::array<GValue, 3> ring{circle[0], circle[1], GValue(15.0 * unit)};
            line(4.0 * unit, 0x000000u, 0.4 * mark.solid);
            pen.Invoke("drawCircle", nullptr, ring);
            line(1.5 * unit, colour, mark.solid);
            pen.Invoke("drawCircle", nullptr, ring);
        }
        line(2.0 * unit, colour, mark.solid);
        if (mark.filled) {
            const std::array<GValue, 2> fill{GValue(colour), GValue(static_cast<double>(mark.solid))};
            pen.Invoke("beginFill", nullptr, fill);
            pen.Invoke("drawCircle", nullptr, circle);
            pen.Invoke("endFill");
        } else
            pen.Invoke("drawCircle", nullptr, circle);
    }
    if (logged < 2) {
        ++logged;
        spdlog::info("Circles: {} drawn, {} frame corners, view {:.0f} by {:.0f}", marks.size(), frame.size(), width, height);
    }
}
}

void GameMarks(std::vector<HudMark> marks, double size, std::vector<HudPoint> frame) {
    if (const auto* tasks = F4SE::GetTaskInterface())
        tasks->AddUITask([marks = std::move(marks), size, frame = std::move(frame)] {
            Guard([&] { Draw(marks, size, frame); });
        });
}

bool GameMarksFailed() { return marksFailed; }

void FloatName(const std::optional<std::array<double, 2>>& at) {
    if (!at && !moved) return;
    if (const auto* tasks = F4SE::GetTaskInterface())
        tasks->AddUITask([at] { Guard([&] { Apply(at); }); });
}
}
