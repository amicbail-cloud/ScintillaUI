#include "PluginState.h"
#include "CoverCore.h"
#include "CoverTest.h"
#include "Damage.h"
#include "LockOn.h"

namespace Scintilla::Plugin {
namespace {
constexpr double kUnitsPerMetre = 70.0;
constexpr std::size_t kMostTriangles = 250, kMostEdges = 150;

bool testOn = true, mapOn = true;
int method = 0;  // 0 the game's cover action, 1 step through the cover animations it has

bool inCover = false;
RE::NiPoint3 enteredAt;
ULONGLONG enteredWhen = 0;
std::string message;
ULONGLONG messageUntil = 0;

std::vector<std::uint32_t> idles;  // cover animations, by form ID
bool listed = false;
std::size_t nextIdle = 0;

std::vector<std::uint32_t> meshes;  // navmeshes near the player, by form ID: looked up again each time they are drawn
ULONGLONG meshesAt = 0;
RE::NiPoint3 meshesFrom;
bool viewUp = false;
unsigned frame = 0;

// For the page and the log: names only, nothing that could break out of a string.
std::string Plain(const char* text) {
    std::string out;
    for (const char* c = text ? text : ""; *c && out.size() < 80; ++c)
        if (std::isalnum(static_cast<unsigned char>(*c)) || std::strchr(" _-.:", *c)) out += *c;
    return out;
}

const char* Text(const char* text) { return text ? text : ""; }

void Say(std::string text) {
    spdlog::info("Cover test: {}", text);
    message = std::move(text);
    messageUntil = GetTickCount64() + 6000;
}

bool MentionsCover(const char* text) {
    std::string lower(text ? text : "");
    for (auto& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return lower.find("cover") != std::string::npos && lower.find("recover") == std::string::npos;
}

// Every cover animation the game has loaded, written to the log: what each is called, which graph plays it, what it
// sits under and whether its conditions pass for the player right now.
void ListIdles(RE::PlayerCharacter& player) {
    if (listed) return;
    listed = true;
    std::vector<RE::TESIdleForm*> found;
    {
        const auto all = RE::TESForm::GetAllForms();
        if (!all.first) return;
        RE::BSAutoReadLock guard{all.second.get()};
        for (const auto& entry : *all.first) {
            auto* idle = entry.second ? entry.second->As<RE::TESIdleForm>() : nullptr;
            if (idle && (MentionsCover(idle->formEditorID.c_str()) || MentionsCover(idle->animEventName.c_str()) ||
                         MentionsCover(idle->animFileName.c_str())))
                found.push_back(idle);
        }
    }
    std::ranges::sort(found, {}, [](const RE::TESIdleForm* idle) { return idle->GetFormID(); });
    spdlog::info("Cover test: {} cover animations", found.size());
    for (auto* idle : found) {
        spdlog::info("Cover idle {:08X} '{}' event '{}' file '{}' graph '{}' under '{}' passes {}", idle->GetFormID(),
            Text(idle->formEditorID.c_str()), idle->animEventName.c_str(), idle->animFileName.c_str(),
            idle->behaviorGraphName.c_str(), idle->parentIdle ? Text(idle->parentIdle->formEditorID.c_str()) : "",
            idle->CheckConditions(&player, nullptr, true));
        if (idle->animEventName.size()) idles.push_back(idle->GetFormID());
    }
}

bool Act(RE::PlayerCharacter& player, RE::DEFAULT_OBJECT which, const char* name) {
    auto* objects = RE::BGSDefaultObjectManager::GetSingleton();
    auto* action = objects ? objects->GetDefaultObject<RE::BGSAction>(which) : nullptr;
    if (!action) {
        Say(std::format("{}: the game has no such action", name));
        return false;
    }
    const bool taken = player.PerformAction(action, nullptr);
    Say(std::format("{} ({:08X}): {}", name, action->GetFormID(), taken ? "accepted" : "refused"));
    return taken;
}

void Leave(RE::PlayerCharacter& player, const char* why) {
    if (!inCover) return;
    inCover = false;
    spdlog::info("Cover test: leaving, {}", why);
    if (method == 0) Act(player, RE::DEFAULT_OBJECT::kActionExitCover, "Exit cover");
    else Act(player, RE::DEFAULT_OBJECT::kActionIdleStopInstant, "Stop animation");
}

bool Readable(const void* p) {
    MEMORY_BASIC_INFORMATION info{};
    return p && VirtualQuery(p, &info, sizeof(info)) && info.State == MEM_COMMIT && !(info.Protect & (PAGE_NOACCESS | PAGE_GUARD));
}

// The library's picture of a navmesh is untried in this game version, so a list is only read if it looks like one.
template <class T>
bool Sound(const T& list) {
    const auto size = list.size();
    return size == 0 || (size < 100000 && Readable(list.data()) && Readable(list.data() + size - 1));
}

bool Sound(const RE::NavMesh& mesh) { return Sound(mesh.vertices) && Sound(mesh.triangles) && Sound(mesh.coverArray); }

// The navmeshes with a corner within reach. Found again every few seconds or after a walk.
void Gather(RE::PlayerCharacter& player) {
    const auto now = GetTickCount64();
    const auto& from = player.data.location;
    if (meshesAt && now - meshesAt < 5000 && std::hypot(from.x - meshesFrom.x, from.y - meshesFrom.y) < 700) return;
    meshesAt = now;
    meshesFrom = from;
    meshes.clear();
    const auto all = RE::TESForm::GetAllForms();
    if (!all.first) return;
    RE::BSAutoReadLock guard{all.second.get()};
    for (const auto& entry : *all.first) {
        auto* mesh = entry.second ? entry.second->As<RE::NavMesh>() : nullptr;
        if (!mesh || !Sound(*mesh)) continue;
        for (const auto& vertex : mesh->vertices) {
            const auto& at = vertex.location;
            if (std::abs(at.x - from.x) < 1400 && std::abs(at.y - from.y) < 1400 && std::abs(at.z - from.z) < 500) {
                meshes.push_back(mesh->GetFormID());
                break;
            }
        }
    }
    static int said = 0;
    if (said < 20) {
        ++said;
        std::size_t triangles = 0, edges = 0;
        for (const auto id : meshes)
            if (auto* form = RE::TESForm::GetFormByID(id); form && form->As<RE::NavMesh>()) {
                triangles += form->As<RE::NavMesh>()->triangles.size();
                edges += form->As<RE::NavMesh>()->coverArray.size();
            }
        spdlog::info("Cover map: {} navmeshes near, {} triangles, {} cover edges", meshes.size(), triangles, edges);
    }
}

void Send(const std::string& text) {
    if (!domReady || !ViewValid()) return;
    const bool gone = text == "null";
    if (!gone) api->Show(g_view);
    api->InteropCall(g_view, "hudCover", text.c_str());
    viewUp = !gone;
    if (gone && !MarkerShowing() && !DamageShowing()) api->Hide(g_view);
}

void Draw(RE::PlayerCharacter& player) {
    const auto* camera = RE::Main::WorldRootCamera();
    if (!camera) return;
    const auto& m = camera->worldToCam;
    const auto project = [&](const RE::NiPoint3& p, double& x, double& y) {
        const auto row = [&](int i) { return m[i][0] * p.x + m[i][1] * p.y + m[i][2] * p.z + m[i][3]; };
        const double depth = row(3);
        if (depth <= 1.0) return false;
        x = (row(0) / depth + 1.0) / 2.0;
        y = (1.0 - row(1) / depth) / 2.0;
        return x > -1.0 && x < 2.0 && y > -1.0 && y < 2.0;
    };
    std::string triangles, edges;
    std::size_t drawn = 0, lines = 0, found = 0;
    const auto& from = player.data.location;
    if (mapOn) {
        Gather(player);
        for (const auto id : meshes) {
            auto* form = RE::TESForm::GetFormByID(id);
            auto* mesh = form ? form->As<RE::NavMesh>() : nullptr;
            if (!mesh || !Sound(*mesh)) continue;
            const auto count = mesh->vertices.size();
            for (const auto& triangle : mesh->triangles) {
                if (drawn >= kMostTriangles) break;
                const auto a = triangle.vertices[0], b = triangle.vertices[1], c = triangle.vertices[2];
                if (a >= count || b >= count || c >= count) continue;
                const RE::NiPoint3* corner[3] = {&mesh->vertices[a].location, &mesh->vertices[b].location,
                    &mesh->vertices[c].location};
                const double cx = (corner[0]->x + corner[1]->x + corner[2]->x) / 3 - from.x;
                const double cy = (corner[0]->y + corner[1]->y + corner[2]->y) / 3 - from.y;
                if (std::hypot(cx, cy) > 10 * kUnitsPerMetre) continue;
                double x[3], y[3];
                if (!project(*corner[0], x[0], y[0]) || !project(*corner[1], x[1], y[1]) || !project(*corner[2], x[2], y[2]))
                    continue;
                triangles += std::format("{}[{:.3f},{:.3f},{:.3f},{:.3f},{:.3f},{:.3f}]", drawn ? "," : "", x[0], y[0],
                    x[1], y[1], x[2], y[2]);
                ++drawn;
            }
            for (const auto& edge : mesh->coverArray) {
                const auto a = edge.vertexArray[0], b = edge.vertexArray[1];
                if (a >= count || b >= count) continue;
                const auto &p = mesh->vertices[a].location, &q = mesh->vertices[b].location;
                if (std::hypot((p.x + q.x) / 2 - from.x, (p.y + q.y) / 2 - from.y) > 15 * kUnitsPerMetre) continue;
                ++found;
                static int raw = 0;
                if (raw < 40) {
                    ++raw;
                    spdlog::info("Cover edge data {:08X}, vertices {} {}, length {:.0f}, rise {:.0f}", edge.data, a, b,
                        std::hypot(q.x - p.x, q.y - p.y), q.z - p.z);
                }
                double x1, y1, x2, y2;
                if (lines >= kMostEdges || !project(p, x1, y1) || !project(q, x2, y2)) continue;
                edges += std::format("{}[{:.3f},{:.3f},{:.3f},{:.3f},{}]", lines ? "," : "", x1, y1, x2, y2,
                    Scintilla::Cover::EdgeType(edge.data));
                ++lines;
            }
        }
    }
    const bool talking = GetTickCount64() < messageUntil;
    Send(std::format("{{\"t\":[{}],\"e\":[{}],\"n\":{},\"m\":\"{}\",\"c\":{}}}", triangles, edges,
        mapOn ? static_cast<int>(found) : -1, talking ? Plain(message.c_str()) : std::string{}, inCover ? 1 : 0));
}
}

void ConfigureCoverTest(const Scintilla::Ini& defaults, const Scintilla::Ini& changes) {
    const auto choice = [&](const char* key, int fallback) {
        for (const auto* ini : {&defaults, &changes})
            if (const auto it = ini->find(key); it != ini->end()) fallback = it->second;
        return fallback;
    };
    const bool section = choice("bSectionCover", 1) != 0;
    testOn = section && choice("bCoverTest", 1) != 0;
    mapOn = section && choice("bCoverMap", 1) != 0;
    method = std::clamp(choice("iCoverTestMethod", 0), 0, 1);
    if (!testOn) inCover = false;
}

bool CoverTestOn() { return testOn; }
bool InCover() { return inCover; }

void CoverTap(RE::PlayerCharacter& player) {
    ListIdles(player);
    if (inCover) {
        Leave(player, "tapped again");
        return;
    }
    enteredAt = player.data.location;
    enteredWhen = GetTickCount64();
    if (method == 0) {
        inCover = Act(player, RE::DEFAULT_OBJECT::kActionEnterCover, "Enter cover");
        return;
    }
    if (idles.empty()) {
        Say("no cover animations found");
        return;
    }
    const auto id = idles[nextIdle++ % idles.size()];
    auto* form = RE::TESForm::GetFormByID(id);
    auto* idle = form ? form->As<RE::TESIdleForm>() : nullptr;
    if (!idle || !player.currentProcess) return;
    const bool played = player.currentProcess->PlayIdle(player, idle, nullptr);
    Say(std::format("{} of {} {}: {}", (nextIdle - 1) % idles.size() + 1, idles.size(),
        Plain(idle->formEditorID.c_str()), played ? "playing" : "refused"));
    inCover = played;
}

void CoverTestStep(RE::PlayerCharacter& player, bool menu, bool holding, double stick) {
    if (!session || menu || (!testOn && !mapOn)) {
        if (menu) messageUntil = 0;
        if (viewUp) Send("null");
        return;
    }
    // Walking off leaves cover, as the game has it.
    if (inCover) {
        const auto& at = player.data.location;
        if (GetTickCount64() - enteredWhen < 1000) enteredAt = at;  // the game may shuffle them into place
        else if (std::hypot(at.x - enteredAt.x, at.y - enteredAt.y) > 90) Leave(player, "moved away");
        else if (!holding && stick > 0.6) Leave(player, "stick pushed");
    }
    const bool anything = mapOn || GetTickCount64() < messageUntil;
    if (!anything) {
        if (viewUp) Send("null");
        return;
    }
    if (++frame % 3 == 0) Draw(player);
}

void DropCover() { inCover = false; }

void ResetCoverTest() {
    inCover = false;
    meshes.clear();
    meshesAt = 0;
    messageUntil = 0;
    if (viewUp) Send("null");
}

bool CoverViewShowing() { return viewUp; }
}
