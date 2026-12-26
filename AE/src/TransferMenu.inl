// Part of Live.cpp, so it can use the same helpers as quick loot and the favourites wheel.
namespace Scintilla::Transfer {
namespace {
using Live::CleanName;
using GValue = RE::Scaleform::GFx::Value;

// ContainerMenuBase members, read by offset because the 1.10 build's headers do not describe that class.
constexpr std::size_t kPlayerEntries = 0x1A0 + 0x60, kContainerEntries = 0x220 + 0x60, kModelManager = 0x2A0, kContainerRef = 0x428;
constexpr std::size_t kMenuMode = 0x410, kVendorActor = 0x474;
// The game's own modes for ContainerMenu.
enum : std::uint32_t { kLoot = 0, kStealing = 1, kPickpocket = 2, kTeammate = 3 };
// ContainerMenuBase::GetInventoryItemByListIndex. A trade keeps staged items outside the two ordinary arrays; this finds both.
constexpr std::size_t kItemByListIndex = 0x1B;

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

bool IsBarter = false;   // which of the two menus OpenMenu() last found

RE::Scaleform::Ptr<RE::IMenu> OpenMenu() {
    auto* ui = RE::UI::GetSingleton();
    if (!ui) return nullptr;
    for (const bool barter : {true, false}) {
        const RE::BSFixedString name(barter ? "BarterMenu" : "ContainerMenu");
        if (!ui->GetMenuOpen(name)) continue;
        auto menu = ui->GetMenu(name);
        if (!menu || !menu->uiMovie) continue;
        IsBarter = barter;
        return menu;
    }
    return nullptr;
}

RE::NiPointer<RE::TESObjectREFR> ContainerOf(RE::IMenu* menu) {
    return Member<RE::ObjectRefHandle>(menu, kContainerRef).get();
}

bool Call(RE::IMenu* menu, const char* function, const GValue* args, std::size_t count, GValue* result = nullptr) {
    GValue code;
    if (!menu->menuObj.IsObject() || !menu->menuObj.GetMember("BGSCodeObj", &code) || !code.IsObject()) {
        spdlog::warn("Transfer menu: the game's code object is missing; {} not sent", function);
        return false;
    }
    return code.Invoke(function, result, args, count);
}

// A part of the game's menu, by the names its own script uses. Undefined when any step is missing.
GValue Part(RE::IMenu* menu, std::initializer_list<const char*> names) {
    GValue at = menu->menuObj;
    for (const char* name : names) {
        GValue next;
        if (!at.IsObject() || !at.GetMember(name, &next)) return GValue{};
        at = next;
    }
    return at;
}

double NumberOf(const GValue& value, double fallback = 0) {
    if (value.IsNumber()) return value.GetNumber();
    if (value.IsInt()) return value.GetInt();
    if (value.IsUInt()) return value.GetUInt();
    return fallback;
}

// The first whole number in a text field, such as "420 (+154)" or "62% ".
int LeadingNumber(const GValue& field) {
    const auto text = Live::Member(field, "text");
    const auto at = text.find_first_of("0123456789");
    return at == std::string::npos ? 0 : std::atoi(text.c_str() + at);
}

// The list the game writes its trade entries into. FallUI keeps its own copy; the game's menu uses the list itself.
GValue TradeList(RE::IMenu* menu, bool inContainer) {
    GValue list = Part(menu, {inContainer ? "containerListArray" : "playerListArray"});
    if (list.IsArray() && list.GetArraySize() > 0) return list;
    return inContainer ? Part(menu, {"ContainerList_mc", "entryList"}) : Part(menu, {"PlayerInventory_mc", "PlayerList_mc", "entryList"});
}

const UiEntry* EntryAt(RE::IMenu* menu, bool inContainer, std::uint32_t index) {
    if (IsBarter) {
        using Fn = const UiEntry* (*)(RE::IMenu*, bool, std::uint32_t);
        auto* const* table = *reinterpret_cast<void* const* const*>(menu);
        return reinterpret_cast<Fn>(table[kItemByListIndex])(menu, inContainer, index);
    }
    auto& entries = Member<RE::BSTArray<UiEntry>>(menu, inContainer ? kContainerEntries : kPlayerEntries);
    return index < entries.size() ? &entries[index] : nullptr;
}

std::uint32_t EntryCount(RE::IMenu* menu, bool inContainer) {
    std::uint32_t size = 0;
    if (IsBarter) {
        const auto list = TradeList(menu, inContainer);
        if (list.IsArray()) size = list.GetArraySize();
    } else size = Member<RE::BSTArray<UiEntry>>(menu, inContainer ? kContainerEntries : kPlayerEntries).size();
    return size > 4000 ? 0 : size;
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
    } else if (auto* armour = object.As<RE::TESObjectARMO>()) {
        out["slots"] = static_cast<std::uint32_t>(armour->bipedModelData.bipedObjectSlots);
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

Json Rows(RE::IMenu* menu, bool inContainer) {
    Json rows = Json::array();
    auto* inventory = RE::BGSInventoryInterface::GetSingleton();
    if (!inventory) return rows;
    const std::uint32_t size = EntryCount(menu, inContainer);
    const GValue trade = IsBarter ? TradeList(menu, inContainer) : GValue{};
    for (std::uint32_t index = 0; index < size; ++index) {
        const auto* found = EntryAt(menu, inContainer, index);
        if (!found) continue;
        const auto& entry = *found;
        auto* item = const_cast<RE::BGSInventoryItem*>(inventory->RequestInventoryItem(entry.invHandle.id));
        const auto stacks = StacksOf(entry);
        if (!item || !item->object || stacks.empty()) continue;
        std::uint32_t count = 0;
        bool equipped = false;
        for (const auto id : stacks) {
            if (const auto* stack = item->GetStackByID(id)) { count += stack->GetCount(); equipped |= stack->IsEquipped(); }
        }
        int incoming = 0;
        if (IsBarter) {
            // The game shows count less barterCount; a negative barterCount is stock on its way into this list.
            GValue shown;
            if (!Live::ArrayItem(trade, index, &shown) || !shown.IsObject()) continue;
            const int staged = static_cast<int>(Live::Number(shown, "barterCount", 0));
            const int left = static_cast<int>(Live::Number(shown, "count", count)) - staged;
            count = static_cast<std::uint32_t>(std::max(0, left));
            incoming = std::max(0, -staged);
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
            if (auto abilities = Mods::LegendaryAbilities(stack->extra.get()); !abilities.empty()) { row["leg"] = true; row["ab"] = abilities; }
            if (auto mods = Live::FavouriteMods(stack->extra.get()); !mods.empty()) {
                std::string joined;
                for (const auto& mod : mods) { if (!joined.empty()) joined += ", "; joined += mod[1].get<std::string>(); }
                row["mods"] = joined;
            }
        }
        if (equipped) row["eq"] = true;
        if (incoming > 0) row["in"] = incoming;
        if (IsBarter) {
            GValue price;
            const GValue args[2] = {GValue(static_cast<std::int32_t>(index)), GValue(inContainer)};
            if (Call(menu, "getItemValue", args, 2, &price)) row["price"] = static_cast<int>(NumberOf(price));
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

// Where the key is in the game's list right now, or -1. Lists are rebuilt after every move, so this is never cached.
int IndexOf(RE::IMenu* menu, bool inContainer, const std::string& key) {
    const std::uint32_t size = EntryCount(menu, inContainer);
    for (std::uint32_t i = 0; i < size; ++i)
        if (const auto* entry = EntryAt(menu, inContainer, i); entry && Key(*entry) == key) return static_cast<int>(i);
    return -1;
}

// What the view has selected, so the pickpocket odds can be asked for it.
struct Selection { bool container = false; std::string id; int count = -1; } selection;

// The game works the odds out and writes them on its own menu; ask for the selected item, then read them.
Json PickOdds(RE::IMenu* menu) {
    if (selection.id.empty()) return nullptr;
    const int index = IndexOf(menu, selection.container, selection.id);
    if (index < 0) return nullptr;
    const GValue args[3] = {GValue(index), GValue(selection.container), GValue(selection.count)};
    if (!Call(menu, "updateItemPickpocketInfo", args, 3)) return nullptr;
    const auto field = Part(menu, {"PickpocketInfo_mc", "Percent_tf"});
    if (!field.IsObject()) return nullptr;
    GValue visible;
    if (field.GetMember("visible", &visible) && visible.IsBoolean() && !visible.GetBoolean()) return nullptr;
    return Json{{"percent", LeadingNumber(field)}, {"side", selection.container ? 1 : 0}, {"id", selection.id}};
}

// The trade so far, as the game's own menu states it.
Json TradeTotals(RE::IMenu* menu) {
    Json out{{"amount", 0}, {"pays", true}, {"vendorCaps", LeadingNumber(Part(menu, {"ContainerInventory_mc", "VendorCaps_tf"}))}};
    const auto panel = Part(menu, {"CapsTransferInfo_mc"});
    GValue visible;
    if (panel.IsObject() && panel.GetMember("visible", &visible) && visible.IsBoolean() && visible.GetBoolean()) {
        out["amount"] = LeadingNumber(Part(menu, {"CapsTransferInfo_mc", "TransferCaps_tf"}));
        const auto arrow = Part(menu, {"CapsTransferInfo_mc", "CapsArrowRight_mc"});
        GValue toVendor;
        out["pays"] = !(arrow.IsObject() && arrow.GetMember("visible", &toVendor) && toVendor.IsBoolean()) || toVendor.GetBoolean();
    }
    const auto invest = Part(menu, {"canInvest"});
    out["canInvest"] = invest.IsBoolean() && invest.GetBoolean();
    return out;
}

// Inspecting puts the model back where the game had it, large in the middle.
bool inspecting = false;

// The game shows the model where its own item card was; ours wants it in the card at the bottom right.
void Place(RE::IMenu* menu, const Placement& place) {
    static std::uintptr_t seen = 0;
    static RE::NiPoint3 home;
    static float homeScale = 0;
    static bool homeCentred = false, homeBounded = false;
    auto& manager = Member<RE::Inventory3DManager>(menu, kModelManager);
    const auto identity = reinterpret_cast<std::uintptr_t>(menu);
    if (identity != seen) {
        if (manager.loadedModels.empty()) return;
        seen = identity;
        inspecting = false;
        home = manager.modelPosition;
        homeScale = manager.modelScale;
        homeCentred = manager.centerOnBoundCenter;
        homeBounded = manager.useBoundForScale;
        spdlog::info("Transfer menu: 3D item centred by shape {}, sized by shape {}", homeCentred, homeBounded);
        spdlog::info("Transfer menu: 3D item starts at x {:.2f} y {:.2f} z {:.2f}, scale {:.2f}, screen coords {}",
                     home.x, home.y, home.z, homeScale, static_cast<bool>(manager.modelPositionInScreenCoords));
    }
    // Items are built round different points; the game can centre and size each by its own bounds.
    // UNVERIFIED in game.
    const bool byShape = place.centre && !inspecting;
    manager.centerOnBoundCenter = byShape || homeCentred;
    manager.useBoundForScale = byShape || homeBounded;
    const bool screen = manager.modelPositionInScreenCoords;
    RE::NiPoint3 target = home;
    // UNVERIFIED in game: the offsets are shares of the screen (screen coords) or of the camera distance (model space).
    if (!inspecting) {
        if (screen) {
            const bool shares = std::abs(home.y) <= 1.5F;
            target.x += (shares ? 1.0F : 1920.0F) * place.across / 100.0F;
            target.y += (shares ? 1.0F : 1080.0F) * place.drop / 100.0F;
        } else {
            const float distance = std::max(10.0F, std::abs(home.y));
            target.x += distance * place.across / 100.0F;
            target.z -= distance * place.drop / 100.0F;
        }
    }
    Engine::SetPosition(manager, target, screen);
    if (homeScale > 0) Engine::SetScale(manager, homeScale * (inspecting ? 100 : place.scale) / 100.0F);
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
    if (!menu) { selection = {}; return out; }
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto container = ContainerOf(menu.get());
    if (!player || !container || container.get() == player || !container->inventoryList) return out;
    const std::uint32_t mode = IsBarter ? kLoot : Member<std::uint32_t>(menu.get(), kMenuMode);
    static std::uintptr_t seen = 0;
    if (const auto identity = reinterpret_cast<std::uintptr_t>(menu.get()); identity != seen) {
        seen = identity;
        spdlog::info("Transfer menu: {} opened, game mode {}", IsBarter ? "BarterMenu" : "ContainerMenu", mode);
    }
    // Power armour, the junk jet and workbenches have menus of their own.
    if (mode > kTeammate) return out;
    out.open = true;
    SetSeeThrough(menu.get());
    auto* ui = RE::UI::GetSingleton();
    out.message = ui && ui->GetMenuOpen(RE::BSFixedString("MessageBoxMenu"));
    Place(menu.get(), place);

    RE::TESObjectREFR* named = container.get();
    RE::NiPointer<RE::TESObjectREFR> vendor;
    if (IsBarter) {
        vendor = Member<RE::ObjectRefHandle>(menu.get(), kVendorActor).get();
        if (vendor) named = vendor.get();
    }
    const char* display = named->GetDisplayFullName();
    Json data{{"name", CleanName(display && *display ? Live::ToUtf8(display) : std::string("Container"), false)},
              {"mine", Rows(menu.get(), false)}, {"other", Rows(menu.get(), true)},
              {"mode", IsBarter ? "barter" : mode == kStealing ? "steal" : mode == kPickpocket ? "pickpocket" : mode == kTeammate ? "companion" : "loot"}};
    const auto weight = Live::ReadWeight();
    if (weight.is_object()) data["carry"] = weight;
    if (mode == kTeammate)
        if (auto* actor = container->As<RE::Actor>()) {
            const auto theirs = Live::ReadWeight(actor);
            if (theirs.is_object()) data["theirCarry"] = theirs;
        }
    if (mode == kPickpocket) {
        const auto odds = PickOdds(menu.get());
        if (odds.is_object()) data["pick"] = odds;
    }
    if (IsBarter) data["trade"] = TradeTotals(menu.get());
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
    const std::uint32_t mode = IsBarter ? kLoot : Member<std::uint32_t>(menu.get(), kMenuMode);
    if (what == "exit") {
        if (!Call(menu.get(), "exitMenu", nullptr, 0))
            if (auto* queue = RE::UIMessageQueue::GetSingleton())
                queue->AddMessage(RE::BSFixedString(IsBarter ? "BarterMenu" : "ContainerMenu"), RE::UI_MESSAGE_TYPE::kHide);
        return;
    }
    if (what == "all") {
        if (!IsBarter && mode != kPickpocket) Call(menu.get(), "takeAllItems", nullptr, 0);
        return;
    }
    if (IsBarter && (what == "accept" || what == "reset" || what == "invest")) {
        Call(menu.get(), what == "accept" ? "sendXButton" : what == "reset" ? "sendYButton" : "confirmInvest", nullptr, 0);
        return;
    }
    if (what == "inspect") {
        inspecting = action.value("on", false);
        return;
    }
    if (what == "count") {
        selection.count = action.value("count", -1);
        return;
    }
    const bool inContainer = action.value("side", 0) == 1;
    const auto id = action.value("id", std::string{});
    const int index = IndexOf(menu.get(), inContainer, id);
    if (index < 0) return;
    if (what == "show") {
        selection = {inContainer, id, -1};
        const GValue args[2] = {GValue(index), GValue(inContainer)};
        Call(menu.get(), "show3D", args, 2);
    } else if (what == "move") {
        const int count = std::max(1, action.value("count", 1));
        const GValue args[3] = {GValue(index), GValue(count), GValue(inContainer)};
        Call(menu.get(), "transferItem", args, 3);
        selection.count = -1;
    } else if (what == "equip" && !IsBarter && mode == kTeammate) {
        const GValue args[2] = {GValue(index), GValue(inContainer)};
        Call(menu.get(), "toggleSelectedItemEquipped", args, 2);
    }
}
}
