#include "../src/DamageCore.h"
#include <cstdio>
#include <cstdlib>

using namespace Scintilla::Damage;

static void Check(bool ok, const char* what) {
    if (!ok) { std::printf("FAIL: %s\n", what); std::exit(1); }
}

int main() {
    Check(Shown(27.4, 40) == 27, "what came off health is shown");
    Check(Shown(0, 12.6) == 13, "the total stands in where there is no health figure");
    Check(Shown(0.2, 0) == 1, "a graze still shows as 1");
    Check(Shown(0, 0) == 0 && Shown(-5, 0) == 0, "nothing for no damage");

    Check(Look("Incendiary Combat Shotgun 12 Gauge") == "fire", "incendiary burns");
    Check(Look("Flamer Flamer Fuel") == "fire", "a flamer burns");
    Check(Look("Cryo Pipe Rifle") == "frost" && Look("Freezing Sledgehammer") == "frost", "cryo");
    Check(Look("Plasma Gun Plasma Cartridge") == "plasma", "plasma");
    Check(Look("Laser Rifle Fusion Cell") == "laser", "laser");
    Check(Look("Gamma Gun Gamma Round") == "radiation", "radiation");
    Check(Look("Fat Man Mini Nuke") == "blast", "a launcher blasts");
    Check(Look("Molotov Cocktail") == "fire", "a molotov burns");
    Check(Look("Lucky Combat Rifle .45 Round").empty() && Look("").empty(), "a plain weapon is a plain number");

    // A camera at the origin looking along +y: x is across, z is up.
    const float m[4][4] = {{1, 0, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 0}, {0, 1, 0, 0}};
    const auto middle = Project(m, 0, 10, 0);
    Check(middle && middle->x == 0.5 && middle->y == 0.5, "dead ahead is the middle");
    const auto up = Project(m, 5, 10, 5);
    Check(up && up->x == 0.75 && up->y == 0.25, "right and up");
    Check(!Project(m, 0, -10, 0), "nothing behind the camera");
    Check(!Project(m, 100, 10, 0), "nothing far off screen");

    Check(Message({0.5, 0.25}, 27, "fire", false, 100) == R"({"x":0.5000,"y":0.2500,"n":27,"fx":"fire","crit":0,"s":100})",
        "the message");
    Check(Message({0.5, 0.5}, 9, "", true, 900).find("\"crit\":1,\"s\":200}") != std::string::npos, "size is held to range");
    std::puts("damage tests passed");
}
