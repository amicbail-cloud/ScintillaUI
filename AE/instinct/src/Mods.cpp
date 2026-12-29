#include "PluginState.h"
#include "Mods.h"

namespace Scintilla::Mods {
std::vector<std::string> LegendaryEffects(const RE::ExtraDataList* extra) {
    std::vector<std::string> out;
    auto* instance = extra ? extra->GetByType<RE::BGSObjectInstanceExtra>() : nullptr;
    if (!instance || !instance->values) return out;
    for (const auto& data : instance->GetIndexData()) {
        if (data.disabled) continue;
        auto* mod = RE::TESForm::GetFormByID<RE::BGSMod::Attachment::Mod>(data.objectID);
        if (!mod) continue;
        auto* point = RE::detail::BGSKeywordGetTypedKeywordByIndex(RE::KeywordType::kAttachPoint, mod->attachPoint.keywordIndex);
        const char* edid = point ? point->GetFormEditorID() : nullptr;
        if (!edid || _strnicmp(edid, "ap_Legendary", 12) != 0) continue;
        const std::string name{RE::TESFullName::GetFullName(*mod)};
        if (!name.empty()) out.push_back(name);
    }
    return out;
}
}
