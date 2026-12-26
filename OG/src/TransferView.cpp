#include "PluginState.h"
#include "Transfer.h"
#include <mutex>

// The transfer menu has a view of its own: it takes the keyboard and mouse while the game's container menu is open.
namespace Scintilla::Plugin {
namespace {
PrismaView view = 0;
bool viewReady = false, shown = false, menuSeen = false, fresh = false;
std::optional<bool> pointerHidden;
std::atomic<bool> queued{false};
std::mutex lock;
std::vector<Json> actions;               // from the view, waiting for the UI thread
std::optional<Transfer::State> latest;   // from the UI thread, waiting for us
std::string lastSent;
Clock::time_point lastRead{};

void OnAction(const char* argument) noexcept {
    try {
        auto action = Json::parse(argument ? argument : "", nullptr, false);
        if (!action.is_object()) return;
        std::lock_guard guard{lock};
        if (actions.size() < 32) actions.push_back(std::move(action));
    } catch (...) {}
}

void Ready(PrismaView readyView) noexcept {
    try {
        Queue([readyView] {
            if (readyView != view || !api || !api->IsValid(view)) return;
            api->RegisterJSListener(view, "transferAction", OnAction);
            api->SetViewRole(view, PRISMA_UI_API::ViewRole::kPanel);
            // While the view has focus these reach it as named actions and the game never sees the press.
            // The D-pad and left stick arrive as arrow keys without binding.
            for (const char* button : {"A", "B", "X", "Y", "LB", "RB", "LT", "RT", "LS", "RS"})
                if (!api->BindControllerAction(view, button, button)) spdlog::warn("Transfer menu: could not bind {}", button);
            api->Hide(view);
            viewReady = true;
        });
    } catch (...) {}
}

void Release() {
    if (!shown) return;
    shown = false;
    lastSent.clear();
    if (view && api->IsValid(view)) {
        api->Unfocus(view);
        api->Hide(view);
    }
}

void Capture(Transfer::Placement place) {
    std::vector<Json> pending;
    {
        std::lock_guard guard{lock};
        // One move per pass: the game rebuilds its lists between frames, and a stale list would move the wrong row.
        auto end = actions.begin();
        while (end != actions.end()) {
            const auto what = end->value("do", std::string{});
            const bool moves = what == "move" || what == "equip" || what == "accept" || what == "reset";
            ++end;
            if (moves) break;
        }
        pending.assign(actions.begin(), end);
        actions.erase(actions.begin(), end);
    }
    for (const auto& action : pending) Transfer::Act(action);
    auto state = Transfer::Read(place);
    std::lock_guard guard{lock};
    latest = std::move(state);
}
}

void CloseTransfer() {
    Release();
    menuSeen = false;
    std::lock_guard guard{lock};
    actions.clear();
    latest.reset();
}

void TransferTick() {
    if (!api || !dataReady) return;
    if (!view || !api->IsValid(view)) {
        viewReady = shown = false;
        static Clock::time_point attempt{};
        if (Clock::now() - attempt < std::chrono::seconds(2)) return;
        attempt = Clock::now();
        view = api->CreateView("ScintillaUI/transfer.html", Ready);
        if (view) api->Hide(view);
        return;
    }
    const auto* ui = RE::UI::GetSingleton();
    const bool open = session && options.live && transferMenu && viewReady && ui &&
        (ui->GetMenuOpen(RE::BSFixedString("ContainerMenu")) || ui->GetMenuOpen(RE::BSFixedString("BarterMenu")));
    if (!open) {
        if (shown || menuSeen) CloseTransfer();
        return;
    }
    if (!menuSeen) { menuSeen = true; fresh = true; lastRead = {}; }

    bool waiting = false;
    std::optional<Transfer::State> state;
    {
        std::lock_guard guard{lock};
        waiting = !actions.empty();
        state.swap(latest);
    }
    const auto now = Clock::now();
    if ((waiting || now - lastRead >= std::chrono::milliseconds(100)) && !queued.exchange(true)) {
        const auto* tasks = F4SE::GetTaskInterface();
        if (tasks) {
            lastRead = now;
            const Transfer::Placement place{transferAcross, transferDrop, transferScale, transferCentre};
            tasks->AddUITask([place] {
                Guard([place] { Capture(place); });
                queued.store(false);
            });
        } else queued.store(false);
    }
    if (!state) return;
    if (!state->open || state->message) { Release(); return; }
    if (!shown) {
        api->Show(view);
        if (!api->Focus(view, false, false)) { api->Hide(view); return; }
        api->SetViewOwnsEscape(view, true);
        pointerHidden.reset();
        shown = true;
        lastSent.clear();
        // A new menu starts from the top; coming back from a message box keeps your place.
        if (fresh) api->InteropCall(view, "transferUpdate", R"({"reset":true})");
        fresh = false;
    }
    const bool pad = api->IsUsingGamepad();
    // With a controller the mouse pointer is only in the way; touching the mouse brings it back.
    if (pointerHidden != pad) {
        using PRISMA_UI_API::CursorPolicy;
        if (PRISMA_UI_API::SetViewCursorPolicy(view, pad ? CursorPolicy::Hidden : CursorPolicy::Default)) pointerHidden = pad;
    }
    state->data["pad"] = pad;
    state->data["fx"] = nameEffects;
    state->data["fallUIIcons"] = packIcons;
    auto text = state->data.dump(-1, ' ', false, Json::error_handler_t::replace);
    if (text != lastSent) {
        api->InteropCall(view, "transferUpdate", text.c_str());
        lastSent = std::move(text);
    }
}
}
