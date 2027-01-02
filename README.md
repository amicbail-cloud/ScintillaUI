# ScintillaUI

A STALKER 2 styled player HUD for Fallout 4, running on PrismaUI F4. Keep the licence files for the bundled libraries when you share it.

| Folder | Game version |
|---|---|
| `OG` | 1.10.163 and 1.10.984 (one DLL) |
| `AE` | 1.11.240 (experimental, as upstream) |

The download contains source code only. The DLL still has to be built on Windows.

## Build with GitHub (nothing to install for compiling)

1. In GitHub Desktop, create a new repository with a `main` branch.
2. Copy everything in this folder into it, including the hidden `.github` folder. Commit and publish. (The website's drag-and-drop upload cannot take this many files.)
3. Open the repository's **Actions** tab and wait for the `ci` run.
4. To get ready-to-install zips, create a tag called `v1.0.0` in GitHub Desktop and push it. The run for the tag makes a draft release containing one zip per game version.

A private repository uses your account's Actions minutes.

## Build on your own PC instead (OG/NG)

Needs Visual Studio 2022 (C++ workload), xmake, a CommonLibF4-NG checkout in `COMMONLIBF4_PATH`, and `PrismaUI_F4_API.h` in `OG/third_party`. The exact versions are pinned in `.github/workflows/ci.yml`. Then run `tools/build.ps1` and `tools/package.ps1` from `OG`.

## Install

You need F4SE, Address Library and PrismaUI F4. MCM is optional. Install the zip with your mod manager. Do not run it alongside another mod that replaces the same parts of the vanilla HUD.

The files land here:

- `Data/F4SE/Plugins/ScintillaUI.dll` and `ScintillaUI.ini`
- `Data/PrismaUI_F4/views/ScintillaUI/`
- `Data/MCM/Config/ScintillaUI/`

## Options

With MCM installed, open **Mod Config > ScintillaUI** from the pause menu. Changes apply when you close the menu.

- **HUD profile:** two looks for the health corner, on the **HUD parts** page. Everything else is the same in both.
  - **Rustlight** (the default): separate health and AP bars, with rings for rads, weight and needs.
  - **Diamondback:** one compact card built around a level diamond, with XP, caps, carry weight, HP, AP, survival needs, resistances (ballistic, energy, radiation, poison) and speed. Figures a chem is raising turn gold. **Bar and icon size** and **Text size** scale it, and the choices below still apply to its parts.
- **Show on screen:** health, stamina, status icons, level bar, location, compass, quest tracker, companions, weapon, limb figure, effects and crosshair each have **Dynamic**, **Always on** and **Always off**. Dynamic parts appear when they matter and then fade. Compass and crosshair start as Always on; the rest start as Dynamic.
- **Enemies and notices:** enemy health bars, boss health bars, enemies on compass, notices and the stealth meter are on or off. "Boss" means a legendary (starred) enemy.

Menus and the Pip-Boy can still hide parts that are set to Always on.

- **Favourites wheel:** draws your 12 favourites as a grouped wheel (rifles, pistols, consumables and so on) with the quick-key numbers, what you hold now, and the details and mods of the highlighted item. The game's own favourites menu stays underneath and keeps the controls. Switch it off in the mod menu to get the original back. Armour and clothing you favourite sit in an Apparel group, and the worn piece gets the same bright arc as the held weapon.

- **Favourites slow time:** the game runs at 25% speed while the wheel is open. Change it with the **Favourites wheel game speed** slider (100 turns it off).
- **Transfer menu:** containers, workshop storage, bodies, companions, settlers and vendors open as two lists (yours and theirs) with category tabs, sortable columns, search and compare. Theft is marked, pickpocketing shows the game's own odds, and stacks over five ask how many. Keyboard, mouse or controller. Two sliders move and size the 3D item, and a switch turns the menu off.

## Check it in game

1. Load a save. The new HUD should appear and the vanilla meters should be gone.
2. Look in `Data/F4SE/Plugins/ScintillaUI.log` for errors.
3. Press **Ctrl+F10** to replay the sample messages.
4. Check the Pip-Boy, dialogue, a loading screen, VATS, a scope and power armour.
5. If the HUD looks wrong with ENB or at 4K, try `bAcceleratedRendering=0` in `PrismaUI_F4.ini`.

## Preview in a browser

Open `index.html#preview` from the view folder for the version with test buttons. `window.runHudDemo()` in the browser console plays a short scripted scene.

## Differences from the task spec

- The view folder is `PrismaUI_F4/views`, which is what PrismaUI F4 reads.
- The page is a fixed 1920×1080 stage scaled to the screen, not `vw`/`vh` units.
- Updates are applied as they arrive rather than queued with `requestAnimationFrame`. The plugin already limits how often it sends them.
- PrismaUI's F12 developer tools need a focused view, and this HUD never takes focus, so debug in a browser.

## Tests

From `OG` or `AE`: `python tools/replay.py` and `python -m pytest tests/test_hud.py tests/test_ui_boundary.py`.
