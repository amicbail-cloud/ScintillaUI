// Part of Live.cpp, so it can use the same helpers as quick loot and the favourites wheel.
namespace Scintilla::Transfer {
namespace {
using Live::CleanName;
using GValue = RE::Scaleform::GFx::Value;

// ContainerMenuBase members, read by offset because the 1.10 build's headers do not describe that class.
constexpr std::size_t kPlayerEntries = 0x1A0 + 0x60, kContainerEntries = 0x220 + 0x60, kModelManager = 0x2A0, kContainerRef = 0x428;

// The calls into the game. The 1.10 build's library gives some of these an OG-only address, so they are spelled out here.
namespace Engine {
#if defined(SCINTILLA_AE)
using RE::PipboyInventoryUtils::FillDamageTypeInfo;
using RE::PipboyInventoryUtils::FillResistTypeInfo;
float Weight(const RE::TESForm* form, const RE::TBO_InstanceData* data) { return RE::TESWeightForm::GetFormWeight(form, data); }
void SetPosition(RE::Inventory3DManager& manager, const RE::NiPoint3& at, bool screen) { manager.SetModelScreenPosition(at, screen); }
void SetScale(RE::Inventory3DManager& manager, float scale) { manager.SetModelScale(scale); }
#else
using Values = RE::BSScrapArray<RE::BSTTuple<std::uint32_t, float>>;
void FillDamageTypeInfo(const RE::BGSInventoryItem& item, const RE::BGSInventoryItem::Stack* stack, Values& values) {
    using Fn = void (*)(const RE::BGSInventoryItem&, const RE::BGSInventoryItem::Stack*, Values&);
    static REL::Relocation<Fn> fn{ REL::RelocationID(928518, 2225234) };
    fn(item, stack, values);
}
void FillResistTypeInfo(const RE::BGSInventoryItem& item, const RE::BGSInventoryItem::Stack* stack, Values& values, float scale) {
    using Fn = void (*)(const RE::BGSInventoryItem&, const RE::BGSInventoryItem::Stack*, Values&, float);
    static REL::Relocation<Fn> fn{ REL::RelocationID(1578434, 2225235) };
    fn(item, stack, values, scale);
}
float Weight(const RE::TESForm* form, const RE::TBO_InstanceData* data) {
    using Fn = float (*)(const RE::TESForm*, const RE::TBO_InstanceData*);
    static REL::Relocation<Fn> fn{ REL::RelocationID(1321341, 2193446) };
    return fn(form, data);
}
void SetPosition(RE::Inventory3DManager& manager, const RE::NiPoint3& at, bool screen) {
    using Fn = void (*)(RE::Inventory3DManager*, const RE::NiPoint3&, bool);
    static REL::Relocation<Fn> fn{ REL::RelocationID(2967, 2249096) };
    fn(&manager, at, screen);
}
void SetScale(RE::Inventory3DManager& manager, float scale) {
    using Fn = void (*)(RE::Inventory3DManager*, float);
    static REL::Relocation<Fn> fn{ REL::RelocationID(1319701, 2249097) };
    fn(&manager, scale);
}
#endif
}

struct UiEntry {
    RE::InventoryInterface::Handle invHandle;
    RE::BSTSmallArray<std::uint16_t, 4> stackIndex;
};
static_assert(sizeof(UiEntry) == 0x20);

#if defined(SCINTILLA_AE)
bool wideIndices = true;
#else
bool wideIndices = false;   // 1.10.163 stores stack numbers in one byte, later builds in two
#endif
std::vector<std::uint32_t> StacksOf(const UiEntry& entry) {
    std::vector<std::uint32_t> out;
    const auto size = entry.stackIndex.size();
    if (size == 0 || size > 512) return out;
    const auto* raw = reinterpret_cast<const std::uint8_t*>(entry.stackIndex.data());
    for (std::uint32_t i = 0; i < size; ++i) {
        std::uint16_t value = 0;
        std::memcpy(&value, raw + i * (wideIndices ? 2 : 1), wideIndices ? 2 : 1);
        out.push_back(value);
    }
    return out;
}

template <class T> T& Member(RE::IMenu* menu, std::size_t offset) { return *reinterpret_cast<T*>(reinterpret_cast<std::byte*>(menu) + offset); }

RE::Scaleform::Ptr<RE::IMenu> OpenMenu() {
    auto* ui = RE::UI::GetSingleton();
    const RE::BSFixedString name("ContainerMenu");
    if (!ui || !ui->GetMenuOpen(name)) return nullptr;
    auto menu = ui->GetMenu(name);
    return menu && menu->uiMovie ? menu : nullptr;
}

RE::NiPointer<RE::TESObjectREFR> ContainerOf(RE::IMenu* menu) {
    return Member<RE::ObjectRefHandle>(menu, kContainerRef).get();
}

bool Call(RE::IMenu* menu, const char* function, const GValue* args, std::size_t count) {
    GValue code;
    if (!menu->menuObj.IsObject() || !menu->menuObj.GetMember("BGSCodeObj", &code) || !code.IsObject()) {
        spdlog::warn("Transfer menu: the game's code object is missing; {} not sent", function);
        return false;
    }
    return code.Invoke(function, nullptr, args, count);
}

std::string Key(const UiEntry& entry) {
    const auto stacks = StacksOf(entry);
    return std::format("{}:{}", entry.invHandle.id, stacks.empty() ? 0 : stacks.front());
}

double Tenth(float value) { return std::round(static_cast<double>(value) * 10.0) / 10.0; }

// Category and sub-category, as the view's tabs name them.
void Sort(Json& out, RE::TESBoundObject& object, const std::string& name) {
    const char* group = "misc";
    const char* icon = "misc";
    if (auto* weapon = object.As<RE::TESObjectWEAP>()) {
        group = "weapon";
        const auto kind = Live::WeaponKind(*weapon);
        const std::string_view kindName = kind.group;
        icon = kindName == "pistol" ? "weapon" : kindName == "grenade" ? "grenade" : kindName == "mine" ? "mine" : kindName == "melee" ? "knife" : "rifle";
    } else if (object.As<RE::TESObjectARMO>()) {
        group = icon = "apparel";
    } else if (auto* aid = object.As<RE::AlchemyItem>()) {
        const auto kind = Live::Classify(*aid, name);
        const std::string_view type = kind.first;
        if (type == "med" || type == "chem") group = icon = "aid";
        else {
            group = "food";
            icon = Live::HasKeyword(*aid, {"ObjectTypeAlcohol"}) ? "booze" : type == "drink" ? "drink" : "cooked";
        }
    } else if (object.As<RE::TESAmmo>()) {
        group = icon = "ammo";
    } else if (object.As<RE::TESObjectBOOK>() || object.GetFormType() == RE::ENUM_FORM_ID::kNOTE) {
        group = icon = "note";
    } else if (auto* misc = object.As<RE::TESObjectMISC>()) {
        if (misc->componentData && !misc->componentData->empty()) group = icon = "junk";
    }
    out["g"] = group;
    out["i"] = icon;
}

void Stats(Json& out, RE::BGSInventoryItem& item, std::uint32_t stackId, const std::string& name) {
    auto& object = *item.object;
    const auto* stack = item.GetStackByID(stackId);
    auto* instance = item.GetInstanceData(stackId);
    out["v"] = item.GetInventoryValue(stackId, false);
    float weight = Engine::Weight(&object, instance);
    if (weight < 0.0F) weight = 0.0F;
    out["w"] = Tenth(weight);
    if (auto* weapon = object.As<RE::TESObjectWEAP>()) {
        const auto& data = instance ? *static_cast<RE::TESObjectWEAP::InstanceData*>(instance) : weapon->weaponData;
        RE::BSScrapArray<RE::BSTTuple<std::uint32_t, float>> damage;
        Engine::FillDamageTypeInfo(item, stack, damage);
        float total = 0;
        for (const auto& type : damage) total += type.second;
        if (total > 0) out["dmg"] = std::lround(total);
        if (data.ammo && Live::IsGun(*weapon)) {
            out["ammo"] = CleanName(Live::Name(data.ammo), true);
            if (data.maxRange > 0) out["rng"] = std::lround(data.maxRange / 70.0F);
        }
    } else if (object.As<RE::TESObjectARMO>()) {
        RE::BSScrapArray<RE::BSTTuple<std::uint32_t, float>> resist;
        Engine::FillResistTypeInfo(item, stack, resist, 1.0F);
        float dr = 0, er = 0, rr = 0;
        for (const auto& type : resist) {
            // PipboyInventoryUtils damage type positions: 1 physical, 4 energy, 6 radiation.
            if (type.first == 1) dr = type.second;
            else if (type.first == 4) er = type.second;
            else if (type.first == 6) rr = type.second;
        }
        out["dr"] = std::lround(dr);
        out["er"] = std::lround(er);
        out["rr"] = std::lround(rr);
    } else if (auto* aid = object.As<RE::AlchemyItem>()) {
        std::string extras;
        for (const auto* effect : aid->listOfEffects) {
            if (!effect || !effect->effectSetting) continue;
            const auto* av = effect->effectSetting->data.primaryAV;
            const char* edid = av ? av->GetFormEditorID() : nullptr;
            const float magnitude = effect->data.magnitude;
            if (magnitude <= 0.0F) continue;
            const auto id = edid ? Live::LowerCase(edid) : std::string{};
            const bool harmful = effect->effectSetting->data.flags.any(RE::EffectSetting::EffectSettingData::Flag::kDetrimental);
            if (id == "health") { if (!out.contains("hp")) out["hp"] = std::lround(harmful ? -magnitude : magnitude); }
            else if (id.find("rad") != std::string::npos && id.find("resist") == std::string::npos) {
                if (!out.contains("rad")) out["rad"] = std::lround(harmful ? magnitude : -magnitude);
            } else if (extras.empty()) {
                const auto label = CleanName(Live::Name(effect->effectSetting), true);
                if (!label.empty()) extras = std::format("{}{} {}", harmful ? "-" : "+", std::lround(magnitude), label);
            }
        }
        if (!extras.empty()) out["ex"] = extras;
        // Uncooked food carries radiation; cooked food does not.
        if (out.value("i", std::string{}) == "cooked" && out.value("rad", 0L) > 0) out["i"] = "raw";
    }
}

Json Rows(RE::IMenu* menu, std::size_t offset) {
    Json rows = Json::array();
    auto* inventory = RE::BGSInventoryInterface::GetSingleton();
    if (!inventory) return rows;
    auto& entries = Member<RE::BSTArray<UiEntry>>(menu, offset);
    if (entries.size() > 4000) return rows;
    for (std::uint32_t index = 0; index < entries.size(); ++index) {
        auto& entry = entries[index];
        auto* item = const_cast<RE::BGSInventoryItem*>(inventory->RequestInventoryItem(entry.invHandle.id));
        const auto stacks = StacksOf(entry);
        if (!item || !item->object || stacks.empty()) continue;
        std::uint32_t count = 0;
        bool equipped = false;
        for (const auto id : stacks) {
            if (const auto* stack = item->GetStackByID(id)) { count += stack->GetCount(); equipped |= stack->IsEquipped(); }
        }
        if (count == 0) continue;
        const std::uint32_t first = stacks.front();
        const char* text = item->GetDisplayFullName(first);
        const auto name = CleanName(text && *text ? Live::ToUtf8(text) : Live::Name(item->object), true);
        if (name.empty()) continue;
        Json row{{"id", Key(entry)}, {"n", name}, {"q", count}};
        Sort(row, *item->object, name);
        Stats(row, *item, first, name);
        if (const auto* stack = item->GetStackByID(first); stack && stack->extra) {
            if (stack->extra->GetByType<RE::ExtraFavorite>()) row["fav"] = true;
            if (!Mods::LegendaryEffects(stack->extra.get()).empty()) row["leg"] = true;
            if (auto mods = Live::FavouriteMods(stack->extra.get()); !mods.empty()) {
                std::string joined;
                for (const auto& mod : mods) { if (!joined.empty()) joined += ", "; joined += mod[1].get<std::string>(); }
                row["mods"] = joined;
            }
        }
        if (equipped) row["eq"] = true;
        rows.push_back(std::move(row));
    }
    return rows;
}

// Where the key is in the game's list right now, or -1. Lists are rebuilt after every move, so this is never cached.
int IndexOf(RE::IMenu* menu, bool inContainer, const std::string& key) {
    auto& entries = Member<RE::BSTArray<UiEntry>>(menu, inContainer ? kContainerEntries : kPlayerEntries);
    if (entries.size() > 4000) return -1;
    for (std::uint32_t i = 0; i < entries.size(); ++i)
        if (Key(entries[i]) == key) return static_cast<int>(i);
    return -1;
}

// The game shows the model where its own item card was; ours wants it at the bottom centre.
void Place(RE::IMenu* menu, const Placement& place) {
    static std::uintptr_t seen = 0;
    static RE::NiPoint3 home;
    static float homeScale = 0;
    auto& manager = Member<RE::Inventory3DManager>(menu, kModelManager);
    const auto identity = reinterpret_cast<std::uintptr_t>(menu);
    if (identity != seen) {
        if (manager.loadedModels.empty()) return;
        seen = identity;
        home = manager.modelPosition;
        homeScale = manager.modelScale;
        spdlog::info("Transfer menu: 3D item starts at x {:.2f} y {:.2f} z {:.2f}, scale {:.2f}, screen coords {}",
                     home.x, home.y, home.z, homeScale, static_cast<bool>(manager.modelPositionInScreenCoords));
    }
    const bool screen = manager.modelPositionInScreenCoords;
    RE::NiPoint3 target = home;
    // UNVERIFIED in game: the drop is a share of the screen (screen coords) or of the camera distance (model space).
    if (screen) target.y += (std::abs(home.y) <= 1.5F ? 1.0F : 1080.0F) * place.drop / 100.0F;
    else target.z -= std::max(10.0F, std::abs(home.y)) * place.drop / 100.0F;
    Engine::SetPosition(manager, target, screen);
    if (homeScale > 0) Engine::SetScale(manager, homeScale * place.scale / 100.0F);
}

void SetSeeThrough(RE::IMenu* menu) {
    GValue root;
    if (menu->uiMovie->GetVariable(&root, "root") && root.IsObject()) root.SetMember("alpha", GValue(0.0));
}
}

void UseWideStackIndices(bool wide) { wideIndices = wide; }

State Read(const Placement& place) {
    State out;
    auto menu = OpenMenu();
    if (!menu) return out;
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto container = ContainerOf(menu.get());
    if (!player || !container || container.get() == player || !container->inventoryList) return out;
    // Picking a pocket has its own odds and warnings, which only the game's menu shows.
    if (auto* actor = container->As<RE::Actor>(); actor && !actor->IsDead(false) && Live::IsSneaking()) return out;
    out.open = true;
    SetSeeThrough(menu.get());
    auto* ui = RE::UI::GetSingleton();
    out.message = ui && ui->GetMenuOpen(RE::BSFixedString("MessageBoxMenu"));
    Place(menu.get(), place);

    const char* display = container->GetDisplayFullName();
    Json data{{"name", CleanName(display && *display ? Live::ToUtf8(display) : std::string("Container"), false)},
              {"mine", Rows(menu.get(), kPlayerEntries)}, {"other", Rows(menu.get(), kContainerEntries)}};
    const auto weight = Live::ReadWeight();
    if (weight.is_object()) data["carry"] = weight;
    int caps = 0;
    if (player->inventoryList) {
        auto& list = *player->inventoryList;
        RE::BSAutoReadLock lock{list.rwLock};
        for (auto& item : list.data)
            if (item.object && item.object->GetFormID() == 0x0000000F) caps += static_cast<int>(item.GetCount());
    }
    data["caps"] = caps;
    out.data = std::move(data);
    return out;
}

void Act(const Json& action) {
    auto menu = OpenMenu();
    if (!menu) return;
    const auto what = action.value("do", std::string{});
    if (what == "exit") {
        if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(RE::BSFixedString("ContainerMenu"), RE::UI_MESSAGE_TYPE::kHide);
        return;
    }
    if (what == "all") {
        Call(menu.get(), "takeAllItems", nullptr, 0);
        return;
    }
    const bool inContainer = action.value("side", 0) == 1;
    const int index = IndexOf(menu.get(), inContainer, action.value("id", std::string{}));
    if (index < 0) return;
    if (what == "show") {
        const GValue args[2] = {GValue(index), GValue(inContainer)};
        Call(menu.get(), "show3D", args, 2);
    } else if (what == "move") {
        const int count = std::max(1, action.value("count", 1));
        const GValue args[3] = {GValue(index), GValue(count), GValue(inContainer)};
        Call(menu.get(), "transferItem", args, 3);
    }
}
}
