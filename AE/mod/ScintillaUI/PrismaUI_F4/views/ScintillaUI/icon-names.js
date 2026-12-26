'use strict';
/* Which FallUI Icon Library picture suits an item, shared by the HUD and the transfer menu.
   s: { n: name, g: group, ic: kind }. Returns null without the icon pack (icons-fallui.js). */
(function () {
  var FAV_GROUP_ICON = { rifle: "AssaultRifle", pistol: "Pistol", shotgun: "CombatShotgun", heavy: "Minigun", melee: "MeleeOneHand", grenade: "Grenade", mine: "Mine", apparel: "Shirt" },
    FAV_NAME_ICONS = [
      [/bottle ?caps?|pre-?war money|\bmoney\b|\bcurrency\b/, "Currency"], [/fusion core/, "Core"], [/fusion cell|energy cell|microfusion|plasma cartridge|\bbattery\b|\bcells?\b/, "Battery"],
      [/shotgun shell|\bshells?\b/, "AmmoShells"], [/\brounds?\b|cartridge|\bammo\b|bullets?|flamer fuel|\bmini ?nuke\b|\bdart\b|cannonball/, "Ammo"],
      [/bobby ?pin|lock ?pick/, "BobbyPin"], [/holotape/, "Holotape"], [/keycard|key ?card/, "Keycard"], [/\bkeys?\b/, "Key"], [/magazine|comic|monthly/, "Magazine"],
      [/\bbook\b|newspaper|journal|\bnote\b|letter|manual|schematic|paper|document|recipe/, "Paper"], [/bobblehead|bobble/, "Bobblehead"], [/lantern|lamp|flashlight/, "Lantern"],
      [/jewel|necklace|wedding|\bring\b|watch/, "Jewel"], [/duct tape|\btape\b|screwdriver|\btools?\b|hammer|pliers|spanner|vise|clamp|wonderglue|\bglue\b|adhesive/, "Tools"],
      [/steel|aluminum|copper|\blead\b|\bgold\b|silver|ingot|\bbrass\b/, "Ingot"], [/leather/, "Leather"], [/cigar|\bbox\b|crate|lunch ?box|toolbox|\bcase\b|carton|cardboard|\bsack\b/, "Boxed"],
      [/\bradio\b/, "Radio"], [/biohazard|nuclear material|radioactive/, "Biohazard"], [/stealth ?boy/, "StealthBoy"], [/teddy|doll|toy\b/, "Atom"],
      [/lever|leveraction/, "Leveraction"], [/assault/, "AssaultRifle"], [/handmade/, "HandmadeRifle"], [/combat rifle/, "CombatRifle"], [/hunting/, "HuntingRifle"],
      [/submachine|smg/, "SMG"], [/radium/, "RadiumRifle"], [/gauss/, "GaussRifle"], [/pipe.*(auto|bolt)|bolt.?action/, "PipeAutoRifle"], [/syringer/, "Syringer"],
      [/laser musket/, "LaserMusket"], [/institute rifle/, "InstituteRifle"], [/institute laser/, "InstituteLaser"], [/gatling/, "GatlingLaser"], [/laser rifle/, "LaserRifle"],
      [/laser (gun|pistol)/, "LaserGun"], [/plasma rifle/, "PlasmaRifle"], [/plasma (gun|pistol)/, "PlasmaGun"], [/flare/, "FlareGun"], [/pipe.*(revolver|pistol|gun)/, "PipeRevolver"],
      [/10 ?mm/, "Pistol10mm"], [/deliverer/, "TheDeliverer"], [/revolver|\.44/, "Revolver"], [/pistol/, "Pistol"], [/double/, "DoubleShotgun"], [/shotgun/, "CombatShotgun"],
      [/fat man/, "FatMan"], [/junk jet/, "JunkJet"], [/minigun/, "Minigun"], [/broadsider/, "Broadsider"], [/missile/, "MissileLauncher"], [/railway/, "RailwayRifle"],
      [/flamer/, "Flamer"], [/harpoon/, "HarpoonGun"], [/acid/, "AcidSoaker"], [/gamma/, "GammaGun"], [/thirst/, "ThirstZapper"], [/cryolator/, "Cryolator"], [/alien/, "Alienblaster"],
      [/paddle/, "PaddleBall"], [/machete/, "Machete"], [/revolution/, "RevSword"], [/sword/, "OfficerSword"], [/switchblade/, "SwitchBlade"], [/shishkebab/, "Shishkebab"],
      [/grognak/, "GrognaksAxe"], [/ripper/, "Ripper"], [/hook/, "PoleHook"], [/knife|bowie/, "CombatKnife"], [/\bboard\b/, "Board"], [/lead pipe/, "LeadPipe"], [/cane/, "WalkingCane"],
      [/sledge/, "SuperSledge"], [/wrench/, "PipeWrench"], [/rolling pin/, "RollingPin"], [/tire iron/, "TireIron"], [/\bbat\b/, "BaseballBat"], [/pool cue/, "PoolCue"], [/baton/, "SecurityBaton"],
      [/power fist/, "PowerFist"], [/gauntlet|claw/, "Gauntlet"], [/boxing/, "BoxingGlove"], [/knuckle/, "Knuckles"],
      [/molotov/, "Molotov"], [/cryo.*grenade|grenade.*cryo/, "GrenadeCryo"], [/pulse.*grenade|grenade.*pulse/, "GrenadePulse"], [/plasma.*grenade|grenade.*plasma/, "GrenadePlasma"],
      [/cryo.*mine|mine.*cryo/, "MineCryo"], [/pulse.*mine|mine.*pulse/, "MinePulse"], [/plasma.*mine|mine.*plasma/, "MinePlasma"],
      [/stimpak|super stimpak/, "MedSyringe"], [/radaway/, "MedPack"], [/rad-?x/, "MedPills"], [/med-?x|psycho/, "MedSyringe2"], [/\bjet\b|inhal/, "MedInhalor"], [/mentats/, "MedPills2"], [/buffout|pills|tablet/, "MedPills"],
      [/nuka|quantum/, "BottleNuka"], [/beer|\bale\b|stout|whiskey|vodka|bourbon|wine|\brum\b|\bgin\b|scotch|moonshine|brew/, "Beer"], [/water/, "Water"], [/stew|soup|chowder|noodle/, "Soup"],
      [/steak|ribs|bacon|jerky|roast|brahmin|stag|mirelurk|bloatfly|bloodbug|radroach|yao guai|mole rat|meat|\bham\b/, "Meat"], [/carrot|corn|mutfruit|tato|melon|razorgrain|gourd|fruit|apple|pepper|vegetable|salad|berry|berries/, "Vegetables"],
      [/mushroom|cap\b|shroom/, "Shroom"], [/cake|pie\b|snack|cookie|cram|candy|bar\b/, "Cake"], [/can\b|beans|spaghetti|pork|cram/, "Canned"],
      [/gas mask|respirator/, "GasMask"], [/mask/, "ArmorMask"], [/goggles|glasses|shades/, "ArmorGoggles"], [/bandana/, "Bandana"], [/fedora|hat\b/, "Fedora"], [/helmet|helm\b/, "ArmorHelmet"],
      [/glove|gauntlet/, "GloveL"], [/dress|gown/, "Dress"], [/jumpsuit|uniform|vault/, "Uniform"], [/suit|tuxedo/, "Suit"], [/vest|armou?r|chest|torso|plate/, "BulletProofVest"], [/boot|\blegs?\b|shoe/, "LegL"], [/backpack/, "Backpack"], [/shirt|top\b/, "Shirt"], [/cap\b/, "Cap"]
    ],
    FAV_IC_ICON = { stimpak: "MedSyringe", radaway: "MedPack", nuka: "BottleNuka", food: "Food", chem: "MedPills", apparel: "Shirt", fist: "Fist", misc: "Sack", ammo: "Ammo" };

  // Words for what something is made of would give clothing a lump of leather or steel.
  var MATERIAL = { Leather: 1, Ingot: 1, Boxed: 1 };

  window.ScintillaIconName = function (s) {
    var lib = window.FALLUI_ICONS, n = String((s && s.n) || "").toLowerCase(), worn = s && s.g === "apparel", i, hit;
    if (!lib) return null;
    for (i = 0; i < FAV_NAME_ICONS.length; i++) {
      hit = FAV_NAME_ICONS[i];
      if (hit[1] && lib[hit[1]] && !(worn && MATERIAL[hit[1]]) && hit[0].test(n)) return hit[1];
    }
    hit = FAV_GROUP_ICON[s && s.g] || FAV_IC_ICON[s && s.ic];
    if (hit && lib[hit]) return hit;
    return lib.Sack ? "Sack" : lib.Boxed ? "Boxed" : null; // every item gets a picture when the icon pack is installed
  };
})();
