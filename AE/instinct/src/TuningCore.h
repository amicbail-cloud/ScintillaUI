#pragma once
// The figures behind the hit chance that the menu can change. Defaults are the mod as designed. No game types.
#include <algorithm>
#include <string_view>

// name, default, lowest, highest. The menu (menu/menu.js) lists the same, and tests/menu_check holds them together.
#define SCINTILLA_TUNING(X) \
    X(ptsBasic, 35, 0, 100) X(ptsGun, 25, 0, 100) X(ptsPerk, 20, 0, 100) X(ptsPer, 10, 0, 100) X(ptsLevel, 10, 0, 100) \
    X(cap, 95, 50, 100) \
    X(crouch, 15, 0, 100) X(braced, 15, 0, 100) X(tightShort, 15, 0, 100) X(tightAuto, 10, 0, 100) X(stanceCap, 30, 0, 150) \
    X(close, 20, 0, 100) X(breath, 15, 0, 100) X(down, 20, 0, 100) X(unaware, 15, 0, 100) X(busy, 10, 0, 100) \
    X(vats, 33, 0, 200) X(stalker, 100, 0, 200) X(mentats, 10, 0, 100) \
    X(walk, 15, 0, 90) X(run, 40, 0, 90) X(unsettled, 30, 0, 90) X(arm, 25, 0, 90) X(across, 30, 0, 90) X(cover, 20, 0, 90) \
    X(sizeTiny, 25, 0, 90) X(sizeSmall, 15, 0, 90) X(sizeLarge, 10, 0, 100) X(sizeHuge, 20, 0, 100) \
    X(rangeShotgun, 8, 2, 40) X(rangePistol, 15, 5, 60) X(rangeAuto, 20, 5, 80) X(rangeHeavy, 25, 5, 90) X(rangeRifle, 35, 10, 120) \
    X(fallShotgun, 18, 5, 30) X(fallPistol, 14, 5, 30) X(fallAuto, 13, 5, 30) X(fallHeavy, 13, 5, 30) X(fallRifle, 11, 5, 30) \
    X(widenLevel, 3, 0, 20) X(widenPer, 2, 0, 10) X(widenRank, 8, 0, 25) \
    X(scope2, 15, 0, 200) X(scope4, 40, 0, 200) X(scope6, 60, 0, 200) X(scope10, 100, 0, 250) \
    X(settleShort, 20, 5, 60) X(settleLong, 30, 5, 80) X(settleRank, 10, 0, 18) X(kick, 23, 0, 100) \
    X(focusSecs, 30, 10, 100) X(focusBonus, 7, 0, 50)

namespace Scintilla {

struct Tuning {
#define SCINTILLA_FIELD(name, def, lo, hi) int name = def;
    SCINTILLA_TUNING(SCINTILLA_FIELD)
#undef SCINTILLA_FIELD
};

inline Tuning tuning;  // what is in force

// Every figure by name: visit(name, value, default, lowest, highest).
template <class Visit>
void EachTuning(Tuning& t, Visit visit) {
#define SCINTILLA_VISIT(name, def, lo, hi) visit(#name, t.name, def, lo, hi);
    SCINTILLA_TUNING(SCINTILLA_VISIT)
#undef SCINTILLA_VISIT
}

// Sets one figure by name, held within its limits. False for a name that is not one.
inline bool SetTuning(Tuning& t, std::string_view wanted, int to) {
    bool found = false;
    EachTuning(t, [&](const char* name, int& value, int, int lo, int hi) {
        if (wanted == name) { value = std::clamp(to, lo, hi); found = true; }
    });
    return found;
}

}
