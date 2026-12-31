// Reads the meshes the player is wearing and holding, to learn how big the body is with its gear on and what shape the
// gun is. The game keeps a copy of each mesh's points; the layout of a skinned mesh's bone list is not in the library,
// so everything is checked before it is read, and a reading that does not hang together is thrown away.
#include "PluginState.h"
#include "Body.h"
#include "Live.h"

namespace Scintilla::Plugin {
namespace {
using namespace Scintilla::Body;

std::mutex guard;
Worn worn;
BodyShapes bare{}, shown{};
std::vector<Limb> bareLimbs;
std::vector<Vec> shownBits;
bool haveBare = false, haveShown = false;

// Main thread only.
std::uint64_t measured = 0;
double wait = 0;
int failures = 0;

// Whether this much memory can be read, so that a wrong guess about a layout is turned away rather than crashing.
bool Readable(const void* at, std::size_t bytes) {
    if (!at || reinterpret_cast<std::uintptr_t>(at) < 0x10000 || bytes > (1u << 24)) return false;
    auto from = static_cast<const std::byte*>(at);
    const auto end = from + bytes;
    while (from < end) {
        MEMORY_BASIC_INFORMATION memory{};
        if (!VirtualQuery(from, &memory, sizeof(memory)) || memory.State != MEM_COMMIT ||
            (memory.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
            return false;
        from = static_cast<const std::byte*>(memory.BaseAddress) + memory.RegionSize;
    }
    return true;
}

template <class T>
struct List {  // how the game lays out a growable array
    const T* data;
    std::uint32_t capacity, pad0, size, pad1;
};
struct SkinBones {  // BSSkin::Instance
    std::byte head[0x10];
    List<void*> bones;
    List<const RE::NiTransform*> worlds;  // where each bone is now
    const std::byte* data;                // BSSkin::BoneData
};
struct BoneBind {  // from the mesh's own space to the bone's
    RE::NiBound bound;
    RE::NiTransform toBone;
};
static_assert(sizeof(List<void*>) == 0x18 && sizeof(BoneBind) == 0x50);

struct Mesh {
    const std::byte* points = nullptr;
    std::uint32_t stride = 0, count = 0;
    bool full = false;
    int skinAt = -1;
};

std::optional<Mesh> Open(RE::BSGeometry& geometry) {
    auto* shape = geometry.IsTriShape();
    if (!shape || geometry.IsDynamicTriShape()) return std::nullopt;
    const auto* data = static_cast<const RE::BSGraphics::TriShape*>(geometry.rendererData);
    if (!Readable(data, sizeof(RE::BSGraphics::TriShape))) return std::nullopt;
    const auto* buffer = data->vertexBuffer;
    if (!Readable(buffer, sizeof(RE::BSGraphics::VertexBuffer))) return std::nullopt;
    auto desc = geometry.vertexDesc;
    Mesh mesh;
    mesh.points = static_cast<const std::byte*>(buffer->data);
    mesh.stride = desc.GetSize();
    mesh.count = shape->numVertices;
    mesh.full = desc.HasFlag(RE::BSGraphics::Vertex::VF_FULLPREC);
    if (desc.HasFlag(RE::BSGraphics::Vertex::VF_SKINNED))
        mesh.skinAt = static_cast<int>(desc.GetAttributeOffset(RE::BSGraphics::Vertex::VA_SKINNING));
    if (mesh.stride < 8 || mesh.stride > 128 || mesh.count < 3) return std::nullopt;
    if (!Readable(mesh.points, static_cast<std::size_t>(mesh.stride) * mesh.count)) return std::nullopt;
    return mesh;
}

Vec Point(const Mesh& mesh, std::uint32_t i) {
    const auto* at = mesh.points + static_cast<std::size_t>(mesh.stride) * i;
    if (mesh.full) {
        float v[3];
        std::memcpy(v, at, sizeof(v));
        return {v[0], v[1], v[2]};
    }
    std::uint16_t v[3];
    std::memcpy(v, at, sizeof(v));
    return {Half(v[0]), Half(v[1]), Half(v[2])};
}

bool Sound(Vec v) { return std::isfinite(v.x + v.y + v.z) && std::abs(v.x) < 1e6 && std::abs(v.y) < 1e6 && std::abs(v.z) < 1e7; }

// A point taken through a transform, with the rotation read either way round.
Vec Through(const RE::NiTransform& t, Vec v, bool flipped) {
    const auto& m = t.rotate.entry;
    const auto e = [&](int i, int j) { return static_cast<double>(flipped ? m[j][i] : m[i][j]); };
    const Vec turned{e(0, 0) * v.x + e(0, 1) * v.y + e(0, 2) * v.z, e(1, 0) * v.x + e(1, 1) * v.y + e(1, 2) * v.z,
        e(2, 0) * v.x + e(2, 1) * v.y + e(2, 2) * v.z};
    return turned * t.scale + Vec{t.translate.x, t.translate.y, t.translate.z};
}

struct Skin {
    const RE::NiTransform* const* worlds = nullptr;
    const BoneBind* binds = nullptr;
    std::uint32_t count = 0;
};

std::optional<Skin> OpenSkin(RE::BSGeometry& geometry) {
    const auto* instance = geometry.skinInstance.get();
    static const std::uintptr_t table = REL::Relocation<std::uintptr_t>{RE::VTABLE::BSSkin__Instance[0]}.address();
    if (!Readable(instance, sizeof(SkinBones)) || *reinterpret_cast<const std::uintptr_t*>(instance) != table)
        return std::nullopt;
    const auto* skin = reinterpret_cast<const SkinBones*>(instance);
    if (!Readable(skin->data, 0x10 + sizeof(List<BoneBind>))) return std::nullopt;
    const auto* binds = reinterpret_cast<const List<BoneBind>*>(skin->data + 0x10);
    const std::uint32_t count = std::min(skin->worlds.size, binds->size);
    if (count == 0 || count > 256) return std::nullopt;
    if (!Readable(skin->worlds.data, sizeof(void*) * count) || !Readable(binds->data, sizeof(BoneBind) * count))
        return std::nullopt;
    for (std::uint32_t i = 0; i < count; ++i)
        if (!Readable(skin->worlds.data[i], sizeof(RE::NiTransform))) return std::nullopt;
    return Skin{skin->worlds.data, binds->data, count};
}

struct Pull { int bone = 0; float weight = 0; };
std::pair<Pull, Pull> Pulls(const Mesh& mesh, std::uint32_t i) {  // the two bones that move a point most
    const auto* at = mesh.points + static_cast<std::size_t>(mesh.stride) * i + mesh.skinAt;
    std::uint16_t weight[4];
    std::uint8_t bone[4];
    std::memcpy(weight, at, sizeof(weight));
    std::memcpy(bone, at + 8, sizeof(bone));
    Pull first, second;
    for (int k = 0; k < 4; ++k) {
        const Pull p{bone[k], Half(weight[k])};
        if (p.weight > first.weight) second = first, first = p;
        else if (p.weight > second.weight) second = p;
    }
    return {first, second};
}

Vec Skinned(const Skin& skin, int bone, Vec v, int way) {
    return Through(*skin.worlds[bone], Through(skin.binds[bone].toBone, v, way & 1), way & 2);
}

// Which way round the rotations are read: a point shared between two bones lands in the same place from either only when
// both are read rightly. Returns how far apart they land, on average, or nothing if no point is shared.
std::optional<double> Apart(const Mesh& mesh, const Skin& skin, int way) {
    double sum = 0;
    int counted = 0;
    const std::uint32_t every = std::max(1u, mesh.count / 200);
    for (std::uint32_t i = 0; i < mesh.count; i += every) {
        const auto [a, b] = Pulls(mesh, i);
        if (b.weight < 0.2f || static_cast<std::uint32_t>(a.bone) >= skin.count ||
            static_cast<std::uint32_t>(b.bone) >= skin.count)
            continue;
        const Vec v = Point(mesh, i);
        const Vec one = Skinned(skin, a.bone, v, way), two = Skinned(skin, b.bone, v, way);
        if (!Sound(one) || !Sound(two)) return std::nullopt;
        sum += std::min(200.0, Length(one - two));
        ++counted;
    }
    if (counted < 8) return std::nullopt;
    return sum / counted;
}

void Walk(RE::NiAVObject* at, std::vector<RE::BSGeometry*>& out, int depth = 0) {
    if (!at || depth > 24 || out.size() > 200 || at->GetAppCulled()) return;
    if (auto* geometry = at->IsGeometry()) {
        out.push_back(geometry);
        return;
    }
    if (auto* node = at->IsNode())
        for (auto& child : node->children) Walk(child.get(), out, depth + 1);
}

// The gun in hand, if one is.
RE::NiAVObject* GunModel(RE::PlayerCharacter& player) {
    if (player.weaponState != RE::WEAPON_STATE::kDrawn || !Scintilla::Live::HeldTraits().gun) return nullptr;
    const auto* biped = player.biped.get();
    if (!biped) return nullptr;
    return biped->GetBipObject(RE::BIPED_OBJECT::kWeaponGun)->partClone.get();
}

// Points over the gun, in the space of the weapon bone: each mesh's own points taken up its chain of parts.
std::vector<Vec> ReadGun(RE::NiAVObject* model, int way) {
    static const RE::BSFixedString weapon{"WEAPON"};
    std::vector<RE::BSGeometry*> parts;
    Walk(model, parts);
    std::vector<Vec> points;
    for (auto* geometry : parts) {
        const auto mesh = Open(*geometry);
        if (!mesh || mesh->skinAt >= 0) continue;
        const std::uint32_t every = std::max(1u, mesh->count / 300);
        for (std::uint32_t i = 0; i < mesh->count && points.size() < 6000; i += every) {
            Vec p = Point(*mesh, i);
            const RE::NiAVObject* up = geometry;
            for (int steps = 0; up && steps < 12 && up->name != weapon; up = up->parent, ++steps)
                p = Through(up->local, p, way & 2);
            if (Sound(p) && Length(p) < 110) points.push_back(p);
        }
    }
    return points;
}

// A plain line along the barrel for a gun whose meshes cannot be read.
std::vector<Vec> PlainGun() {
    const auto traits = Scintilla::Live::HeldTraits();
    const bool pistol = traits.pistol && !traits.rifle;
    std::vector<Vec> out;
    for (double y = pistol ? -3.0 : -18.0; y <= (pistol ? 16.0 : 40.0); y += 4.0) out.push_back({0, y, 1.5});
    return out;
}

bool Measure(const std::vector<RE::BSGeometry*>& meshes, RE::NiAVObject* gun, const BodyShapes& shapes,
    const std::vector<Limb>& limbs) {
    Fitter fitter(shapes, limbs);
    int read = 0, skinned = 0, way = -1;
    int noPoints = 0, noBones = 0, unsure = 0;  // why the rest were not read
    double best = 0;
    for (auto* geometry : meshes) {
        if (!geometry->skinInstance) continue;
        ++skinned;
        const auto mesh = Open(*geometry);
        const auto skin = OpenSkin(*geometry);
        if (!mesh || mesh->skinAt < 0 || static_cast<std::uint32_t>(mesh->skinAt) + 12 > mesh->stride) {
            ++noPoints;
            continue;
        }
        if (!skin) {
            ++noBones;
            continue;
        }
        if (way < 0) {
            double closest = 3.0;  // units: further apart than this and the reading is wrong
            for (int w = 0; w < 4; ++w)
                if (const auto apart = Apart(*mesh, *skin, w); apart && *apart < closest) closest = *apart, way = w;
            if (way < 0) {
                ++unsure;
                continue;
            }
            best = closest;
        } else if (const auto apart = Apart(*mesh, *skin, way); apart && *apart > 6.0) {
            ++unsure;
            continue;
        }
        const std::uint32_t every = std::max(1u, mesh->count / 500);
        for (std::uint32_t i = 0; i < mesh->count; i += every) {
            const auto [a, b] = Pulls(*mesh, i);
            if (a.weight <= 0 || static_cast<std::uint32_t>(a.bone) >= skin->count) continue;
            const Vec p = Skinned(*skin, a.bone, Point(*mesh, i), way);
            const auto& carrier = skin->worlds[a.bone]->translate;
            const Vec bone{carrier.x, carrier.y, carrier.z};
            if (Sound(p) && Sound(bone)) fitter.Add(p, bone);
        }
        ++read;
    }

    Worn now;
    const bool good = fitter.Count() > 200;
    if (good) now.sizes = fitter.Fit();
    if (gun) {
        const auto points = ReadGun(gun, way < 0 ? 0 : way);
        const bool readGun = points.size() >= 12;
        now.gun = readGun ? Spread(points, 48) : PlainGun();
        double low = 1e9, high = -1e9;
        for (const auto& p : now.gun) low = std::min(low, p.y), high = std::max(high, p.y);
        spdlog::info("Body: gun {} from {} points, {:.0f} behind the grip to {:.0f} ahead", readGun ? "read" : "standing in",
            points.size(), -low, high);
    }
    spdlog::info("Body: {} of {} worn meshes read, {} points, rotations read way {}, out by {:.2f}; not read: {} "
        "without points, {} without bones, {} that did not agree", read, skinned, fitter.Count(), way, best, noPoints,
        noBones, unsure);
    for (int i = 0; good && i < kParts; ++i)
        spdlog::info("Body:   {} side {:.1f} front {:.1f} back {:.1f}", kPartNames[i], now.sizes[i].side,
            now.sizes[i].front, now.sizes[i].back);
    std::scoped_lock lock{guard};
    worn = std::move(now);
    return good;
}
}

void BodyStep(RE::PlayerCharacter& player, double dt, bool still) {
    wait -= dt;
    if (wait > 0 || !still) return;
    wait = 0.5;
    BodyShapes shapes;
    std::vector<Limb> limbs;
    {
        std::scoped_lock lock{guard};
        if (!haveBare) return;
        shapes = bare;
        limbs = bareLimbs;
    }
    auto* root = player.Get3D();
    if (!root) return;
    std::vector<RE::BSGeometry*> meshes;
    Walk(root, meshes);
    auto* gun = GunModel(player);
    std::uint64_t mark = 1469598103934665603ull;
    const auto mix = [&](const void* p) { mark = (mark ^ reinterpret_cast<std::uintptr_t>(p)) * 1099511628211ull; };
    for (auto* geometry : meshes)
        if (geometry->skinInstance) mix(geometry);
    mix(gun);
    if (mark == measured) return;
    // Meshes can still be loading just after a change: tried a few times before giving up on this set.
    if (Measure(meshes, gun, shapes, limbs) || ++failures >= 4) {
        measured = mark;
        failures = 0;
    } else
        wait = 2.0;
}

void ResetBody() {
    measured = 0;
    failures = 0;
    wait = 1.0;
    std::scoped_lock lock{guard};
    worn = {};
    haveBare = haveShown = false;
}

Worn WornNow() {
    std::scoped_lock lock{guard};
    return worn;
}

void NoteBare(const BodyShapes& shapes, std::vector<Limb> limbs) {
    std::scoped_lock lock{guard};
    bare = shapes;
    bareLimbs = std::move(limbs);
    haveBare = true;
}

void NoteShapes(const BodyShapes& shapes, std::vector<Vec> carried) {
    std::scoped_lock lock{guard};
    shown = shapes;
    shownBits = std::move(carried);
    haveShown = true;
}

bool ShownShapes(BodyShapes& shapes, std::vector<Vec>& carried) {
    std::scoped_lock lock{guard};
    if (!haveShown) return false;
    shapes = shown;
    carried = shownBits;
    return true;
}
}
