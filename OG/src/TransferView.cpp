#include "PluginState.h"
#include "Transfer.h"
#include <mutex>

// The transfer menu has a view of its own: it takes the keyboard and mouse while the game's container menu is open.
namespace Scintilla::Plugin {
namespace {
PrismaView view = 0;
bool viewReady = false, shown = false, gamepadMenu = false, menuSeen = false;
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
            const bool moves = end->value("do", std::string{}) == "move";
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
    const bool open = session && options.live && transferMenu && viewReady && ui && ui->GetMenuOpen(RE::BSFixedString("ContainerMenu"));
    if (!open) {
        if (shown || menuSeen) CloseTransfer();
        return;
    }
    // Controller players keep the game's menu: ours is keyboard and mouse only for now.
    if (!menuSeen) { menuSeen = true; gamepadMenu = api->IsUsingGamepad(); lastRead = {}; }
    if (gamepadMenu) return;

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
            const Transfer::Placement place{transferDrop, transferScale};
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
        shown = true;
        lastSent.clear();
        api->InteropCall(view, "transferUpdate", R"({"reset":true})");
    }
    auto text = state->data.dump(-1, ' ', false, Json::error_handler_t::replace);
    if (text != lastSent) {
        api->InteropCall(view, "transferUpdate", text.c_str());
        lastSent = std::move(text);
    }
}
}
