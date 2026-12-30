#include "PluginState.h"
#include "FloatName.h"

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
}

void FloatName(const std::optional<std::array<double, 2>>& at) {
    if (!at && !moved) return;
    if (const auto* tasks = F4SE::GetTaskInterface())
        tasks->AddUITask([at] { Guard([&] { Apply(at); }); });
}
}
