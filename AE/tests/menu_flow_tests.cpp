// The order the menu comes up in, and what happens when the game takes the controls back.
#include "MenuCore.h"
#include <cstdio>

using Scintilla::Menu::Flow;
using Do = Flow::Do;
using State = Flow::State;

static int passed = 0, failed = 0;
#define CHECK(x) do { if (x) ++passed; else { ++failed; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

// Opened, up and holding the controls, at time 1.
static Flow Opened() {
    Flow f;
    f.Open(0);
    f.Step(0.5, true, false, false);
    f.Step(1.0, true, false, false);
    return f;
}

int main() {
    {   // waits for the page and for the pause menu to go, shows, then takes the controls a moment later
        Flow f;
        CHECK(f.Step(0, true, false, false) == Do::Nothing);
        f.Open(0);
        CHECK(!f.Up());
        CHECK(f.Step(0.1, false, false, false) == Do::Nothing);
        CHECK(f.Step(0.2, true, true, false) == Do::Nothing);
        CHECK(f.Step(0.3, true, false, false) == Do::Show);
        CHECK(f.Up());
        CHECK(f.Step(0.4, true, false, false) == Do::Nothing);
        CHECK(f.Step(0.7, true, false, false) == Do::Focus);
        CHECK(f.state == State::Open);
        CHECK(f.Step(0.8, true, false, true) == Do::Nothing);
    }
    {   // a page that never loads is given up on
        Flow f;
        f.Open(0);
        CHECK(f.Step(10, false, false, false) == Do::Nothing);
        CHECK(f.Step(15.1, false, false, false) == Do::Close);
    }
    {   // controls lost: asked for again twice, then the menu is closed
        Flow f = Opened();
        CHECK(f.Step(2.0, true, false, false) == Do::Nothing);
        CHECK(f.Step(2.6, true, false, false) == Do::Focus);
        CHECK(f.tries == 1);
        CHECK(f.Step(2.7, true, false, false) == Do::Nothing);
        CHECK(f.Step(3.3, true, false, false) == Do::Focus);
        CHECK(f.Step(3.4, true, false, false) == Do::Nothing);
        CHECK(f.Step(4.0, true, false, false) == Do::Close);
    }
    {   // a moment without them does not count
        Flow f = Opened();
        CHECK(f.Step(2.0, true, false, false) == Do::Nothing);
        CHECK(f.Step(2.2, true, false, true) == Do::Nothing);
        CHECK(f.Step(9.0, true, false, false) == Do::Nothing);
        CHECK(f.tries == 0);
    }
    {   // the pause menu over it closes it, and opening again starts afresh
        Flow f = Opened();
        CHECK(f.Step(2.0, true, true, true) == Do::Close);
        f.Close();
        CHECK(!f.Up());
        CHECK(f.Step(3.0, true, false, false) == Do::Nothing);
        f.Open(4.0);
        CHECK(f.tries == 0);
        CHECK(f.Step(4.1, true, false, false) == Do::Show);
    }
    std::printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
